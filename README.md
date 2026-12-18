# flipper · 0.9.0 Beta

패드나 건반으로 샘플을 연주하고, 소리를 자르거나 늘려 새로 녹음할 수 있는 샘플러입니다. Repitch, Stretch, Grain을 하나의 flipper에서 사용합니다.

[다운로드](https://github.com/arcadiatripper/flipper-sampler/releases/tag/v0.9.0-beta) · [한국어 매뉴얼](https://arcadiatripper.com/ko/flipper/manual/) · [가이드](https://arcadiatripper.com/ko/flipper/guide/)

Slice a recording, play it on pads or keys, and resample the result with effects. Repitch, Stretch and Grain are part of one instrument.

[Downloads](https://github.com/arcadiatripper/flipper-sampler/releases/tag/v0.9.0-beta) · [English manual](https://arcadiatripper.com/en/flipper/manual/) · [Guide](https://arcadiatripper.com/en/flipper/guide/)

## 설치와 사용 · Installation

- [macOS 11+ · Universal, AU / VST3 / Standalone](docs/INSTALL_mac.md)
- [Windows x64 · VST3](docs/INSTALL_windows.md) · [Windows 설치 파일 확인과 연주 점검 · Windows quick check](docs/CHECK_windows.md)

베타는 자동으로 업데이트되지 않습니다. 작업 중인 곡은 복사본에서 먼저 확인해 주세요. Mac 빌드는 임시 서명이며 Apple 공증을 받지 않았습니다. Windows 빌드는 서명되지 않았습니다.

Automatic updates are off for this beta. Test a copy of your session first. The Mac build is ad hoc signed and has not been notarized by Apple. The Windows build is unsigned.

## Build from source

Use CMake 3.22 or newer, Git and a C++20 toolchain. The JUCE submodule pins the exact dependency. Use a recursive checkout.

```sh
git clone --recurse-submodules https://github.com/arcadiatripper/flipper-sampler.git
cd flipper-sampler
```

### macOS

Use Xcode command line tools and Ninja. These commands build and stage the release without installing it.

```sh
cmake -S . -B build-mac -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_OSX_DEPLOYMENT_TARGET=11.0 '-DCMAKE_OSX_ARCHITECTURES=arm64;x86_64' \
  -DFLIPPER_MAC_LOCAL_UPGRADE=ON -DFLIPPER_PUBLIC_UPDATES=OFF
cmake --build build-mac --target flipper_AU flipper_VST3 flipper_Standalone flipper_engine_tests flipper_selftest flipper_hosttest
bash tools/stage_macos.sh build-mac build-mac/package
python3 tests/test_mac_install.py build-mac/package
```

### Windows

See [Windows build and test instructions](docs/WINDOWS.md). In a VS 2022 Developer PowerShell, run `.\tools\build_windows.bat`.

## Licences

Original source is under the [MIT licence](LICENSE). The combined plug-in binaries are distributed under [AGPLv3](LICENSE-AGPL.txt). See [third-party notices](THIRD_PARTY_NOTICES.txt), [licences](docs/LICENSING.md) and [contributing](CONTRIBUTING.md).
