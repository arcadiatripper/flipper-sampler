# flipper 0.9.0 Beta · Windows x64

[배포 ZIP으로 바로 설치하고 연주 점검하기 · Test the released VST3](CHECK_windows.md)

## 소스 빌드 · Build from source

Visual Studio 2022에서 C++를 사용한 데스크톱 개발과 Windows SDK를 준비합니다. CMake 3.22 이상과 Git이 필요합니다. 개발자 PowerShell에서 아래 명령을 실행하세요.

Install Visual Studio 2022 with Desktop development with C++, MSVC v143, a Windows SDK, CMake 3.22+ and Git. Run these commands from a Developer PowerShell.

```powershell
git clone --recurse-submodules https://github.com/arcadiatripper/flipper-sampler.git
cd flipper-sampler
.\tools\build_windows.bat
```

The script builds an x64 Release VST3 and checks the engine, playback, WAV, session recall, UI and loading in a test host. Reports are in `build-win-local/checks-*`. It leaves your DAW and plug-in directories alone.

빌드와 검사 결과는 `build-win-local`에서 확인합니다. 실제 설치는 자동으로 진행하지 않습니다.

[Install the complete VST3 folder · 플러그인 설치](INSTALL_windows.md)
