# flipper 0.9.0 Beta · Windows 연주 점검

Windows 10/11 x64용 VST3입니다. 별도로 빌드하거나 매니저를 설치하지 않아도 됩니다. `flipper.vst3`는 DAW의 악기 트랙에서 엽니다.

[Windows ZIP 받기](https://github.com/arcadiatripper/flipper-sampler/releases/download/v0.9.0-beta/flipper-0.9.0-beta-Windows-x64.zip) · [릴리스와 확인 파일](https://github.com/arcadiatripper/flipper-sampler/releases/tag/v0.9.0-beta) · [매뉴얼](https://arcadiatripper.com/ko/flipper/manual/)

## 1. 설치 전에 확인할 것

서명 전 베타입니다. 공식 릴리스의 Windows ZIP은 8,206,853바이트입니다. 다운로드한 폴더에서 PowerShell로 아래 두 줄을 실행하면 파일 내용이 이 배포본과 같은지 확인할 수 있습니다.

```powershell
$zip = Get-Item -LiteralPath '.\flipper-0.9.0-beta-Windows-x64.zip'
($zip.Length -eq 8206853) -and ((Get-FileHash -LiteralPath $zip.FullName -Algorithm SHA256).Hash -eq '160ec2658cf620200409d6f6b06bedf8c6cfffb9e73739508f702af796cf82d6')
```

`True`가 나오면 파일 내용이 일치합니다. 다르거나 Windows에서 실행을 차단하면 진행을 멈추고 배포처와 파일을 확인하세요.

1. 곡을 저장하고 DAW와 플러그인 호스트를 완전히 종료해 주세요.
2. ZIP을 별도 폴더에 푸세요. 같은 이름의 기존 설치본이 있으면 DAW의 검색 경로 밖에 보관해 주세요.
3. **`flipper.vst3` 폴더 전체**를 `C:\Program Files\Common Files\VST3\`에 복사하세요. Windows가 관리자 권한을 요청할 수 있습니다. 최종 경로는 `C:\Program Files\Common Files\VST3\flipper.vst3\Contents\x86_64-win\flipper.vst3`입니다.
4. 새 프로젝트의 악기 목록에서 **tripper → flipper**를 하나만 열어 주세요. 문제가 있으면 DAW를 종료하고 이번에 복사한 폴더만 치운 뒤 기존 설치본을 원래 위치에 되돌리세요.

## 2. 실제로 연주해 보기

- [ ] 한글 이름의 짧은 WAV를 끌어다 놓고 파형과 소리를 확인합니다. 패드를 짧게 눌렀을 때 **홀드**는 손을 떼면 멈추고 **트리거**는 조각 끝까지 재생합니다. 멜로디에서도 ADSR을 끄고 비교합니다.
- [ ] 멜로디의 **원키 ↕**를 위아래로 끕니다. 한 번에 반음씩, Shift와 함께라면 한 옥타브씩 바뀝니다. 두 번 눌러 `C#2`와 `49`를 각각 입력하면 같은 건반을 가리킵니다.
- [ ] 지금 쓰는 오디오 설정으로 패드 연타, 여러 음을 겹친 Stretch, 이펙트를 켠 연주를 해 봅니다. 끊기면 해당 구간과 CPU 미터를 적습니다. 다른 프로그램이나 기존 작업의 오디오 설정은 바꿀 필요가 없습니다.
- [ ] 같은 구간을 두 번 내보내 첫 음, 늘어진 소리, 끝의 잔향을 비교합니다. 녹음한 소리를 WAV로 내보내 새 트랙에서 들어 봅니다.
- [ ] 테스트 곡을 저장하고 DAW를 닫았다가 엽니다. 샘플, 조각 위치, 원키와 이펙트가 그대로 돌아오는지 확인합니다.
- [ ] 평소 모니터 배율에서 한글과 영어 버튼이 잘리거나 마우스와 파형 위치가 어긋나는지 확인합니다.

문제를 기록할 때는 Windows 버전, DAW 버전, 화면 배율, 샘플레이트, 버퍼 크기와 재현 순서를 적어 주세요. 작업 중인 곡이나 개인 샘플을 공유할 필요는 없습니다.

## 3. 빌드와 자동 검사

배포 ZIP의 소스는 [4a2b213](https://github.com/arcadiatripper/flipper-sampler/commit/4a2b21317f892838e7ef2d5fd54c37079ec37c2b)입니다. [Windows 자동 검사](https://github.com/arcadiatripper/flipper-sampler/actions/runs/50271987472)에서 엔진 405개, 기능 396개, 시험용 VST3 호스트 27개가 통과했습니다. 실제 사용 중인 DAW와 오디오 인터페이스에서의 연주는 위 목록으로 확인해 주세요.

[소스 빌드](WINDOWS.md) · [설치 및 복원](INSTALL_windows.md)

## Windows quick check

Download the unsigned x64 VST3 from the official release. The PowerShell check above should return `True`. Save your session and close all hosts before following the [installation instructions](INSTALL_windows.md). Keep the entire bundle together and keep any previous copy outside the VST3 search path.

Try a new session first. Load a WAV, compare Hold and Trigger, and enter C#2 or MIDI 49 as the root. Play overlapping Stretch notes, export WAV twice and reopen the saved session. Report the host version, audio settings and steps to reproduce any problem. The automated checks use a dedicated test host. Your DAW and audio interface still need a listening test.
