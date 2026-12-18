#!/bin/zsh -f
# flipper — (c) tripper by RENÉ
# SPDX-License-Identifier: MIT
emulate -LR zsh
set -euo pipefail
export PATH=/usr/bin:/bin:/usr/sbin:/sbin
umask 077
die() { print -ru2 -- "$*"; exit 1; }
[[ $EUID -ne 0 && ${HOME:-} == /* && -d "$HOME" ]] || die "Run from your normal macOS account without sudo."

# The packaged installer always installs all three Universal bundles. The source tree's
# developer tool also stages plug-ins only, including arm64 quick builds.
bundles=("flipper.component" "flipper.vst3" "flipper.app")
locations=("Library/Audio/Plug-Ins/Components" "Library/Audio/Plug-Ins/VST3" "Applications")
archs=(arm64 x86_64)
if (( $# == 0 )); then
  cd "${0:A:h}"
elif [[ $# == 3 && $1 == --developer-plugins && -d $2 && ( $3 == arm64 || $3 == universal ) ]]; then
  cd -- "$2"
  bundles[3]=()
  locations[3]=()
  if [[ $3 == arm64 ]]; then archs=(arm64); fi
else
  die "Run install.command without arguments."
fi
home="${HOME:A}"
base="$home/Library/Application Support/tripper/Flipper Backups"
version=0.9.0
channel=Beta
parts=("${(@s:.:)version}")
auVersion=$(( parts[1]*65536 + parts[2]*256 + parts[3] ))
autoload -Uz is-at-least

checkHosts() {
  local rc=0
  pgrep -ixU "$EUID" 'flipper|Logic Pro( X)?|REAPER|Live|Cubase( [0-9.]+)?|Studio One|BitwigStudio|FL Studio' >/dev/null || rc=$?
  [[ $rc != 0 ]] || die "DAW와 flipper을 종료하고 다시 실행하세요. Close your DAW and flipper first."
  [[ $rc == 1 ]] || die "실행 중인 앱을 확인할 수 없습니다. Could not check running applications."
}

# Big Sur lacks plutil's raw extraction format. PlistBuddy and codesign require no developer tools.
field() { /usr/libexec/PlistBuddy -c "Print :$2" "$1/Contents/Info.plist"; }
checkBundle() {
  local b="$1" kind="$2" role="$3" ver metadata links cpu tag
  [[ -d "$b" && ! -L "$b" && -f "$b/Contents/Info.plist" && -x "$b/Contents/MacOS/flipper" ]] || die "Incomplete or linked bundle $b"
  links=$(find "$b" ! -type d ! -type f -print)
  [[ -z "$links" ]] || die "Linked or special file left in place at $b"
  [[ "$(field "$b" CFBundleIdentifier)" == com.tripper.flipper && "$(field "$b" CFBundleExecutable)" == 'flipper' ]] || die "Unexpected product $b"
  ver=$(field "$b" CFBundleShortVersionString)
  [[ "$ver" =~ '^[0-9]+\.[0-9]+\.[0-9]+$' && "$(field "$b" CFBundleVersion)" == "$ver" ]] || die "Cannot verify version $b"
  case "$kind" in
    component)
      [[ "$(field "$b" CFBundlePackageType)" == BNDL &&
         "$(field "$b" AudioComponents:0:type)" == aumu &&
         "$(field "$b" AudioComponents:0:subtype)" == Flpr &&
         "$(field "$b" AudioComponents:0:manufacturer)" == Trpr &&
         "$(field "$b" AudioComponents:0:factoryFunction)" == flipperAUFactory ]] || die "Unexpected AU $b"
      if [[ $role == new ]]; then
        [[ "$(field "$b" AudioComponents:0:version)" == "$auVersion" ]] || die "Unexpected AU version $b"
      fi ;;
    vst3)
      metadata="$b/Contents/Resources/moduleinfo.json"
      [[ "$(field "$b" CFBundlePackageType)" == BNDL && -f "$metadata" ]] &&
        grep -Eq '^[[:space:]]*"CID"[[:space:]]*:[[:space:]]*"ABCDEF019182FAEB54727072466C7072"' "$metadata" &&
        grep -Eq '^[[:space:]]*"CID"[[:space:]]*:[[:space:]]*"ABCDEF011234ABCD54727072466C7072"' "$metadata" || die "Unexpected VST3 $b"
      ;;
    app) [[ "$(field "$b" CFBundlePackageType)" == APPL ]] || die "Unexpected app $b" ;;
    *) die "Unknown format $kind" ;;
  esac
  tag=$(field "$b" TripperReleaseChannel 2>/dev/null || :)
  if [[ $role == old ]]; then
    is-at-least "$ver" "$version" || die "더 최신 버전은 유지합니다. Newer version left in place at $b"
    if [[ "$ver" == "$version" && -n "$channel" && "$tag" != "$channel" ]]; then
      die "같은 버전의 정식판 또는 채널 미표기본은 유지합니다. Same-version protected at $b"
    fi
    return
  fi
  [[ "$ver" == "$version" ]] || die "Unexpected version $b"
  [[ "$tag" == "${channel:-Stable}" ]] || die "Unexpected release channel $b"
  for cpu in "${archs[@]}"; do
    codesign --verify --strict --deep --architecture "$cpu" "$b"
  done
}

# The detached ZIP checksum must be checked separately against the trusted source.
# Recompute hashes of known files only. Do not interpret paths supplied by a manifest.
verifyContents() {
  local b
  for b in "${bundles[@]}"; do
    shasum -a 256 "$b/Contents/MacOS/flipper" || return 1
  done
}
[[ -f SHA256SUMS.txt && ! -L SHA256SUMS.txt ]] || die "Package checksums missing"
checkHosts
parents=()
for i in {1..$#bundles}; do
  b="$bundles[i]"
  checkBundle "$b" "${b:e}" new
  parents+=("$home/$locations[i]")
  [[ ! -e "/$locations[i]/$b" ]] || die "시스템 설치본을 먼저 확인하세요. System-wide copy found in /$locations[i]."
done
verifyContents | cmp -s - SHA256SUMS.txt || die "파일 검사 실패. Package checksum mismatch."
for folder in "$base" "${parents[@]}"; do
  [[ "${folder:A}" == "$folder" && ! -L "$folder" ]] || die "Linked folder left in place at $folder. Use manual installation."
done
mkdir -p "$base" "${parents[@]}"

# Serialise installers for this user. The advisory lock is released even on process exit.
lock="$base/.install.lock"
[[ ! -L "$lock" && ( ! -e "$lock" || -f "$lock" ) ]] || die "Unexpected lock at $lock"
: >> "$lock"
zmodload zsh/system
zsystem flock -t 0 -f lockfd "$lock" || die "다른 설치 작업이 진행 중입니다. Another installation is running."
ids=()
device=$(stat -f %d "$base")
for i in {1..$#bundles}; do
  b="$bundles[i]"
  target="$parents[i]/$b"
  [[ "$(stat -f %d "$parents[i]")" == "$device" ]] || die "Use manual installation for a separate volume."
  [[ ! -L "$target" ]] || die "Linked bundle left in place at $target"
  if [[ -e "$target" ]]; then
    checkBundle "$target" "${b:e}" old
    ids+=("$(stat -f '%d:%i' "$target")")
  else
    ids+=(missing)
  fi
done

backup=$(mktemp -d "$base/$(date +%Y%m%d-%H%M%S)-XXXXXXXX")
print -r -- "Backup  $backup"
mkdir "$backup/new"
newids=()
for b in "${bundles[@]}"; do
  ditto "$b" "$backup/new/$b"
  checkBundle "$backup/new/$b" "${b:e}" new
  newids+=("$(stat -f '%d:%i' "$backup/new/$b")")
done
(cd "$backup/new" && verifyContents) | cmp -s - SHA256SUMS.txt || die "Staged package checksum mismatch."

doneOK=0
attempted=0
restoreBundles() {
  (( doneOK )) && return 0
  set +e
  print -ru2 -- "설치 실패. 이전 버전 복구 중입니다. Restoring previous files from $backup"
  local i b target
  for ((i=attempted; i>=1; --i)); do
    b="$bundles[i]"
    target="$parents[i]/$b"
    if [[ -d "$target" && ! -L "$target" && "$(stat -f '%d:%i' "$target")" == "$newids[i]" ]]; then
      mv "$target" "$backup/new/$b" || print -ru2 -- "Check the new copy at $target"
    fi
    if [[ -d "$backup/$b" ]]; then
      if [[ ! -e "$target" && ! -L "$target" ]] && mv "$backup/$b" "$target"; then
        print -r -- "Restored  $target"
      else
        print -ru2 -- "Restore manually from $backup/$b"
      fi
    fi
  done
}
trap restoreBundles EXIT
trap 'exit 1' INT TERM HUP
checkHosts
for i in {1..$#bundles}; do
  attempted=$i
  b="$bundles[i]"
  target="$parents[i]/$b"
  if [[ $ids[i] != missing ]]; then
    [[ -d "$target" && ! -L "$target" && "$(stat -f '%d:%i' "$target")" == "$ids[i]" ]] || die "Installation changed at $target"
    mv "$target" "$backup/$b"
  fi
  [[ ! -e "$target" && ! -L "$target" ]] || die "Installation changed at $target"
  mv "$backup/new/$b" "$target"
  checkBundle "$target" "${b:e}" new
  cmp "$b/Contents/MacOS/flipper" "$target/Contents/MacOS/flipper"
  print -r -- "Installed  $target"
done
doneOK=1
rmdir "$backup/new"
print -r -- "flipper $version${channel:+ $channel} 설치 완료 · ${(j: / :)bundles}"
print 'Logic에서 이전 버전이 보이면 플러그인 관리자에서 flipper만 다시 스캔하세요.'
