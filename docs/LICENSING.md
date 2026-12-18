# Licences · 라이선스

## 한국어

- **우리 코드**: 우리가 쓴 파일은 모두 MIT예요(엔진, 플러그인과 화면, 테스트, 도구, 스크립트). 파일마다 `SPDX-License-Identifier: MIT`.
- **배포 플러그인**: AU · VST3 · 스탠드얼론은 JUCE 9와 Rubber Band를 함께 묶어요.
  - JUCE 9.0.3(빌드에 쓰는 버전)은 AGPLv3 또는 JUCE 상용 라이선스예요.
  - Rubber Band는 GPL-2.0-or-later라서 GPLv3로 쓸 수 있고, GPLv3 코드는 AGPLv3 작품과 묶을 수 있어요(GPLv3 13조).
  - 그래서 배포 바이너리 전체는 **AGPL-3.0**(`LICENSE-AGPL.txt`)이고, 소스(이 저장소)를 공개해요. 우리 파일은 그 안에서도 MIT 그대로예요.
- **외부 코드** (`THIRD_PARTY_NOTICES.txt`, `tools/make_notices.py`로 만듦):

| 외부 코드 | 라이선스 | 허용(퍼미시브)? |
| --- | --- | --- |
| JUCE 9.0.3 | AGPLv3 또는 상용 | 아니요 |
| Rubber Band (R3 굽기) | GPL-2.0-or-later | 아니요 |
| Signalsmith Stretch, Signalsmith DSP | MIT | 예 |
| Airwindows (`src/`만), Airwindows Consolidated | MIT | 예 |
| dsp-model (사운드 칩 모델) | ISC | 예 |
| libFLAC, libogg, libvorbis, Opus, opusfile, libopusenc (JUCE 안) | BSD | 예 |
| 글꼴 (Fredoka, NanumSquareRound, Barlow, Do Hyeon, IBM Plex Sans KR, DotGothic16, NeoDunggeunmo, Jersey 15, Galmuri) | SIL OFL 1.1 | 예 (프로그램에 넣어 팔 수 있음, 글꼴만 따로 팔 수는 없음) |

## English

- **Our code**: every file we wrote is MIT (engine, plug-in and screens, tests, tools, scripts), each with `SPDX-License-Identifier: MIT`.
- **The distributed plug-in**: the AU, VST3 and Standalone combine JUCE 9 and Rubber Band.
  - JUCE 9.0.3 (the version we build with) is AGPLv3 or the commercial JUCE licence.
  - Rubber Band is GPL-2.0-or-later, so it can be used as GPLv3, and GPLv3 code may be combined with an AGPLv3 work (GPLv3 section 13).
  - So the binaries as a whole are **AGPL-3.0** (`LICENSE-AGPL.txt`), with their source (this repository) published. Our files stay MIT inside them.
- **Third-party code**: see the table above and `THIRD_PARTY_NOTICES.txt`. Only JUCE and Rubber Band are not permissive.
