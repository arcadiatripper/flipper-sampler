# flipper — (c) tripper by RENÉ
# SPDX-License-Identifier: MIT
"""Run with a locally built and extracted macOS package. Every test uses a fresh temporary home.

The tests never run code supplied by the package. The script from this checkout must match.
Only the mock process list, mock system-wide path and explicit failure points are substituted.
"""
from pathlib import Path
import argparse
import hashlib
import os
import plistlib
import shlex
import shutil
import subprocess
import sys
import tempfile
if sys.platform == 'darwin':
    import fcntl

BUNDLES = ('flipper.component', 'flipper.vst3', 'flipper.app')
PARENTS = ('Library/Audio/Plug-Ins/Components', 'Library/Audio/Plug-Ins/VST3', 'Applications')
BACKUPS = Path('Library/Application Support/tripper/Flipper Backups')
INSTALLER = Path(__file__).resolve().parents[1] / 'installer/install.command'


def digest(f):
    with f.open('rb') as src:
        sha = hashlib.sha256()
        for chunk in iter(lambda: src.read(1024*1024), b''):
            sha.update(chunk)
        return sha.hexdigest()


def fingerprint(bundle):
    if not bundle.exists():
        return None
    return {str(f.relative_to(bundle)): digest(f) for f in bundle.rglob('*') if f.is_file()}


def manifest(root, bundles=BUNDLES):
    lines = []
    for b in bundles:
        path = b + '/Contents/MacOS/flipper'
        lines.append(digest(root/path) + '  ' + path + '\n')
    (root/'SHA256SUMS.txt').write_text(''.join(lines), encoding='utf-8')


def mutate_plist(bundle, update):
    plist = bundle / 'Contents/Info.plist'
    meta = plistlib.loads(plist.read_bytes())
    update(meta)
    plist.write_bytes(plistlib.dumps(meta))


def replace_once(script, before, after):
    if script.count(before) != 1:
        raise RuntimeError('Review the test injection point: ' + before)
    return script.replace(before, after)


def simulate(text, home, name):
    # A mock of pgrep with its documented statuses. No need to quit a real DAW or change a system folder.
    rc = {'busy': 0, 'unavailable': 3}.get(name, 1)
    guard = f'[[ "${{HOME:A}}" == {shlex.quote(str(home.resolve()))} ]] || exit 98\n'
    processes = f'pgrep() {{ return {rc}; }}'
    if name == 'opened_during_install':
        processes = 'gates=0\npgrep() { (( ++gates > 1 )); }'
    text = replace_once(text, 'checkHosts() {', guard + processes + '\ncheckHosts() {')
    text = replace_once(text, '"/$locations[i]/$b"', '"$home/mock-system/$locations[i]/$b"')
    publish = 'mv "$backup/new/$b" "$target"'
    if name in ('rollback', 'fresh_failure'):
        text = replace_once(text, publish, 'if (( i == 2 )); then exit 66; fi\n  '+publish)
    if name == 'interrupted':
        text = replace_once(text, publish, publish+'\n  if (( i == 3 )); then kill -TERM $$; fi')
    if name == 'staging_failure':
        stage = 'ditto "$b" "$backup/new/$b"'
        text = replace_once(text, stage, 'if [[ "$b" == *.app ]]; then exit 65; fi\n  '+stage)
    return text


def run_one(original, previous, name):
    with tempfile.TemporaryDirectory(prefix='flipper-mac-') as temp:
        td = Path(temp)
        root, home = td / '검사 묶음', td / '임시 홈'
        root.mkdir()
        home.mkdir()
        script = root / 'install.command'
        text = INSTALLER.read_text(encoding='utf-8')
        script.write_text(simulate(text, home, name), encoding='utf-8')
        shutil.copyfile(original/'SHA256SUMS.txt', root/'SHA256SUMS.txt')
        targets, legacy = [], []
        prefs = home / 'Library/Application Support/tripper/flipper/settings.xml'
        music = home / 'Music/flipper/나의 테이크.wav'
        for f in (prefs, music):
            f.parent.mkdir(parents=True)
            f.write_bytes(b'keep')
        for bundle, parent in zip(BUNDLES, PARENTS):
            shutil.copytree(original / bundle, root / bundle, symlinks=True)
            dest = home / parent
            dest.mkdir(parents=True)
            target = dest / bundle
            targets.append(target)
            sentinel = dest / bundle.replace('flipper.', 'flipper grain.') / 'original'
            sentinel.parent.mkdir()
            sentinel.write_bytes(b'legacy')
            legacy.append(sentinel)
            if name not in ('fresh', 'fresh_failure'):
                prior = original if name.startswith('same_') else previous
                shutil.copytree(prior / bundle, target, symlinks=True)
                if original == prior:
                    # Distinguish the previous installation even in a same-version repair test.
                    (target/'marker').write_bytes(b'previous')
        if name == 'swapped':
            (root / BUNDLES[0]).rename(root / 'tmp')
            (root / BUNDLES[1]).rename(root / BUNDLES[0])
            (root / 'tmp').rename(root / BUNDLES[1])
            manifest(root)  # The format check must work even if the package manifest matches.
        if name == 'newer':
            mutate_plist(targets[1], lambda d: d.update(CFBundleVersion='0.10.0', CFBundleShortVersionString='0.10.0'))
        if name == 'same_stable':
            mutate_plist(targets[1], lambda d: d.update(TripperReleaseChannel='Stable'))
        if name == 'same_unknown':
            mutate_plist(targets[2], lambda d: d.pop('TripperReleaseChannel', None))
        if name == 'wrong_channel':
            mutate_plist(root / BUNDLES[0], lambda d: d.update(TripperReleaseChannel='Stable'))
        if name == 'wrong_au':
            mutate_plist(root/BUNDLES[0], lambda d: d['AudioComponents'][0].update(subtype='Flgr'))
        if name == 'wrong_vst3':
            meta = root / BUNDLES[1] / 'Contents/Resources/moduleinfo.json'
            meta.write_bytes(meta.read_bytes().replace(b'54727072466C7072', b'54727072466C6772'))
        if name == 'unknown':
            mutate_plist(targets[0], lambda d: d.update(CFBundleIdentifier='com.tripper.flippergrain'))
        if name == 'relocated':
            parent = targets[1].parent
            parent.rename(td / 'elsewhere')
            parent.symlink_to(td / 'elsewhere', target_is_directory=True)
        if name == 'linked':
            targets[0].rename(td/'kept')
            targets[0].symlink_to(td/'kept', target_is_directory=True)
        if name == 'linked_payload':
            exe = root / BUNDLES[0] / 'Contents/MacOS/flipper'
            exe.rename(td / 'elsewhere')
            exe.symlink_to(td / 'elsewhere')
        if name == 'damaged':
            (root / BUNDLES[2] / 'Contents/Resources/THIRD_PARTY_NOTICES.txt').write_bytes(b'incomplete')
        if name == 'checksum':
            (root/'SHA256SUMS.txt').write_text('mismatch\n', encoding='utf-8')
        if name == 'duplicate':
            (home/'mock-system'/PARENTS[1]/BUNDLES[1]).mkdir(parents=True)
        developer = name in ('dev_arm64', 'dev_universal')
        if name in ('arm_only', 'dev_arm64'):
            for bundle in (BUNDLES[:2] if developer else BUNDLES[1:2]):
                exe = root / bundle / 'Contents/MacOS/flipper'
                subprocess.run(['lipo', str(exe), '-thin', 'arm64', '-output', str(exe)], check=True)
            manifest(root)
        cmd = ['/bin/zsh', '-f', str(script)]
        if developer:
            (root / BUNDLES[2]).rename(td / 'excluded')
            manifest(root, BUNDLES[:2])
            cmd += ['--developer-plugins', str(root), name[4:]]
        old = [fingerprint(t) for t in targets]
        env = {'HOME':str(home), 'CFFIXED_USER_HOME':str(home), 'TMPDIR':temp+'/',
               'PATH':'/usr/bin:/bin:/usr/sbin:/sbin', 'LC_ALL':'en_US.UTF-8'}
        (home/BACKUPS).mkdir(parents=True, exist_ok=True)
        with (home/BACKUPS/'.install.lock').open('a') as lock:
            if name == 'concurrent':
                fcntl.lockf(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
            run = subprocess.run(cmd, env=env, cwd=root, capture_output=True, text=True, timeout=60)
        expected = {'fresh':0, 'upgrade':0, 'same_beta':0, 'manual_remove_restore':0, 'dev_arm64':0, 'dev_universal':0,
                    'rollback':66, 'fresh_failure':66, 'staging_failure':65}.get(name, 1)
        if run.returncode != expected:
            raise AssertionError(f'installer status={run.returncode}, expected {expected}\n' +
                                 (run.stdout+run.stderr).replace(temp,'TEMP').replace(str(original),'ZIP')[-1200:])
        reason = {'swapped':'Unexpected AU', 'wrong_au':'Unexpected AU', 'wrong_vst3':'Unexpected VST3',
                  'newer':'Newer version', 'unknown':'Unexpected product', 'relocated':'Linked folder',
                  'linked':'Linked bundle', 'linked_payload':'Linked or special file',
                  'same_stable':'Same-version protected', 'same_unknown':'Same-version protected',
                  'wrong_channel':'Unexpected release channel',
                  'checksum':'checksum mismatch', 'duplicate':'System-wide copy', 'opened_during_install':'Close your DAW',
                  'concurrent':'Another installation', 'busy':'Close your DAW', 'unavailable':'Could not check'}.get(name)
        if reason and reason not in run.stderr:
            raise AssertionError('did not reach expected check: ' + reason)
        if any(f.read_bytes()!=b'keep' for f in (music,prefs)) or any(f.read_bytes()!=b'legacy' for f in legacy):
            raise AssertionError('user or legacy file changed')
        if expected == 0:
            backups = [f for f in (home / BACKUPS).iterdir() if f.is_dir()]
            if len(backups) != 1:
                raise AssertionError('unexpected backup count')
            for i, target in enumerate(targets):
                if developer and i == 2:
                    if fingerprint(target) != old[i] or (backups[0]/BUNDLES[i]).exists():
                        raise AssertionError('developer install touched the standalone app')
                    continue
                if fingerprint(target) != fingerprint(root / BUNDLES[i]):
                    raise AssertionError('updated bundle differs')
                if fingerprint(backups[0]/BUNDLES[i]) != old[i]:
                    raise AssertionError('backup differs')
            if name == 'manual_remove_restore':
                trash = home / '.Trash'
                trash.mkdir()
                for target in targets:
                    target.rename(trash / target.name)
                    shutil.copytree(backups[0] / target.name, target)
                if [fingerprint(t) for t in targets] != old:
                    raise AssertionError('manual rollback differs')
                if any(f.read_bytes()!=b'keep' for f in (music,prefs)) or any(f.read_bytes()!=b'legacy' for f in legacy):
                    raise AssertionError('manual removal damaged user or legacy files')
        else:
            if [fingerprint(t) for t in targets] != old:
                raise AssertionError('previous installation changed')
            if name == 'interrupted' and run.stdout.count('Restored  ') != 3:
                raise AssertionError('did not reach interruption after third replacement')
            if name == 'linked' and not targets[0].is_symlink():
                raise AssertionError('target link changed')
        print(f'PASS {name} status={run.returncode}', flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('package', type=Path)
    parser.add_argument('--previous', type=Path)
    args = parser.parse_args()
    if sys.platform != 'darwin' or os.geteuid() == 0:
        parser.error('Run on macOS without sudo')
    for package in (args.package, args.previous or args.package):
        for name in BUNDLES:
            bundle = package/name
            if not bundle.is_dir() or bundle.is_symlink() or any(f.is_symlink() for f in bundle.rglob('*')):
                parser.error('Expected ordinary, unlinked local bundles')
    if (args.package/'install.command').read_bytes() != INSTALLER.read_bytes():
        parser.error('Run on a package from this checkout')
    checks = ['fresh', 'upgrade', 'swapped', 'newer', 'unknown', 'wrong_au', 'wrong_vst3', 'relocated', 'linked', 'damaged', 'checksum',
              'duplicate', 'arm_only', 'rollback', 'fresh_failure', 'staging_failure', 'interrupted', 'concurrent',
              'busy', 'unavailable', 'opened_during_install', 'linked_payload', 'manual_remove_restore',
              'dev_arm64', 'dev_universal', 'same_beta', 'same_stable', 'same_unknown', 'wrong_channel']
    failed = 0
    for name in checks:
        try:
            run_one(args.package, args.previous or args.package, name)
        except (AssertionError, OSError, subprocess.SubprocessError) as error:
            print('FAIL', name, error, flush=True)
            failed += 1
    print(f'{len(checks)} checks, {failed} failed')
    return int(failed != 0)


if __name__ == '__main__':
    raise SystemExit(main())
