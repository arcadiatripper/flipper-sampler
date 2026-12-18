// flipper — (c) tripper by RENÉ
// SPDX-License-Identifier: MIT
#include "I18n.h"

#include <map>
#include <string>
#include <mutex>

namespace i18n
{
namespace
{
bool& flag()
{
    static bool ko = false;
    return ko;
}

// The words come from the design page's W, DESC and TIPS tables (easy words, SPEC §8). Tips are markup: <b>…</b>
// is a highlighted word, <br> a new line.
juce::StringArray& repeatedKeys()
{
    static juce::StringArray r;
    return r;
}

const std::map<juce::String, juce::String>& table()
{
    static const auto t = [] {
        std::map<juce::String, juce::String> m;
        // (0.7.2) a key added twice: the second overwrote the first silently (the MIDI list's "record stop" read 판 멈춤
        // 시간); every repeat is kept for the test that fails on it
        auto add = [&m] (const char* en, const char* ko) {
            const auto key = juce::String::fromUTF8 (en);
            if (m.count (key) != 0)
                repeatedKeys().add (key);
            m[key] = juce::String::fromUTF8 (ko);
        };

        // header
        add ("undo", "되돌리기");
        add ("redo", "다시하기");
        add ("sound", "소리");
        add ("soon", "준비 중");
        add ("stop all", "모두 멈추기");
        add ("volume", "볼륨");
        add ("help", "도움말");
        add ("settings", "설정");
        add ("night", "밤");
        add ("day", "낮");
        add ("tempo", "템포");

        // flips (a whole flip in a .flip file)
        add ("new flip", "새 플립");
        add ("ping-pong", "핑퐁");
        add ("echo ping-pong", "에코 핑퐁");
        add ("<b>ping-pong</b> digital echo: the repeats go left and right in turn (off: each side echoes itself)<br>digital only", "<b>핑퐁</b> 디지털 에코: 반복이 왼쪽 오른쪽 번갈아 나와요 (끄면 양쪽이 각자 메아리)<br>디지털 모드에서만");
        add ("record a take", "녹음하기");
        add ("side-chain input", "사이드체인 입력");
        add ("resample output 1", "출력 1 리샘플링");
        add ("next bar", "다음 마디");
        add ("until stopped", "멈출 때까지");
        add ("start recording", "녹음 시작");
        add ("stop recording", "녹음 멈춤");
        add ("waiting for the next bar", "다음 마디를 기다리는 중");
        add ("waiting for the DAW to play, then the next bar", "DAW 재생을 기다리는 중 (그다음 마디부터)");
        add ("the last take stopped at 2 minutes, the most a take holds", "지난 녹음은 2분에서 멈췄어요 (한 번에 최대 2분)");
        add ("the take goes to the sampler", "녹음은 샘플러로 들어가요");
        add ("the take goes to cell %d", "녹음은 셀 %d에 들어가요");
        add ("recording %s s", "녹음 중 %s s");  // (0.7.2, #52: a value on the screen says s; sentences say 초)
        add ("turn on flipper's side-chain input in the DAW and send a track to it", "DAW에서 flipper의 사이드체인 입력을 켜고 트랙을 보내 주세요");
        add ("the take becomes the sample when it stops (up to 2 minutes)", "멈추면 녹음한 것이 샘플이 돼요 (최대 2분)");
        add ("the take", "녹음본");
        add ("the take is kept in %s", "녹음 파일은 %s에 있어요");
        add ("set the DAW tempo to %s BPM to land on the grid", "DAW 템포를 %s BPM으로 맞추면 박자에 맞아요");
        add ("flips", "플립");
        add ("no flips yet", "아직 플립이 없어요");
        add ("save this flip", "이 플립 저장");
        add ("saved, nothing changed", "저장됨, 바뀐 것 없음");
        add ("save as a new flip...", "새 플립으로 저장...");
        add ("open a flip...", "플립 열기...");
        add ("discard", "버리기");
        add ("rename \"%s\"...", "\"%s\" 이름 바꾸기...");
        add ("delete \"%s\"", "\"%s\" 삭제");
        add ("open flip folder", "플립 폴더 열기");
        add ("delete flip", "플립 삭제");
        add ("move \"%s\" to the Trash?", "\"%s\" 파일을 휴지통으로 옮길까요?");  // (0.7.2, #30: no particle right after a name: 를/을 hangs on its last letter)
        add ("delete", "삭제");
        add ("cancel", "취소");
        add ("save flip", "플립 저장");
        add ("rename flip", "플립 이름 바꾸기");
        add ("name", "이름");
        add ("save", "저장");
        add ("rename", "이름 바꾸기");
        add ("\"%s\" already exists. replace it?", "\"%s\" 파일이 이미 있어요. 덮어쓸까요?");
        add ("replace", "덮어쓰기");
        add ("my flip", "내 플립");
        add ("open \"%s\"?", "\"%s\" 파일을 열까요?");
        add ("this flip is not saved yet.", "지금 플립은 아직 저장되지 않았어요.");
        add ("the changes to \"%s\" are not saved.", "\"%s\"에서 바꾼 것이 저장되지 않았어요.");
        add ("open", "열기");
        add ("ok", "확인");
        add ("default", "기본");
        add ("load a sample first", "먼저 샘플을 불러와 주세요");
        add ("the flip could not be saved", "플립을 저장하지 못했어요");
        add ("the flip could not be opened", "플립을 열지 못했어요");
        add ("the flip could not be renamed", "플립 이름을 바꾸지 못했어요");
        add ("a flip with this name already exists", "같은 이름의 플립이 이미 있어요");
        add ("type a name", "이름을 써 주세요");
        add ("not a flip file", "플립 파일이 아니에요");
        add ("the flip is damaged", "플립 파일이 손상됐어요");
        add ("this flip was made with a newer flipper. update flipper to open it", "새 버전 flipper에서 만든 플립이에요. flipper를 업데이트해 주세요");

        // row 1: the sample
        add ("sample", "샘플");
        add ("open a sample", "샘플 열기");
        add ("drop a sample here", "샘플을 여기에 끌어다 놓으세요");
        add ("loading...", "불러오는 중...");
        // (0.6.4) the settings' mouse and keys
        add ("mouse and keys", "마우스와 키");
        add ("knobs: drag up or down \xc2\xb7 shift + drag: fine \xc2\xb7 double-click, alt-click or cmd-click: back to the default \xc2\xb7 click the number: type a value",
             "노브: 위아래로 끌기 \xc2\xb7 Shift + 끌기: 미세 조절 \xc2\xb7 두 번 클릭, Alt-클릭, Cmd-클릭: 기본값으로 \xc2\xb7 숫자를 클릭: 값 입력");
        add ("pads: click plays the slice and picks it \xc2\xb7 shift-click or cmd-click: pick several (no sound) to edit them together",
             "패드: 클릭하면 슬라이스가 울리고 골라짐 · Shift-클릭, Cmd-클릭: 여러 개 고르기(소리 없이), 한꺼번에 편집");
        add ("waveform: double-click adds a marker, on a marker removes it \xc2\xb7 drag a marker to move it \xc2\xb7 alt: no snapping \xc2\xb7 shift-click or cmd-click: pick several markers \xc2\xb7 delete: remove the picked markers",
             "파형: 두 번 클릭하면 마커 추가, 마커 위에서는 지움 \xc2\xb7 마커를 끌어 옮기기 \xc2\xb7 Alt: 자석 끄기 \xc2\xb7 Shift-클릭, Cmd-클릭: 마커 여러 개 고르기 \xc2\xb7 지우기 키(\xe2\x8c\xab): 고른 마커 지우기");
        add ("waveform: scroll or pinch zooms \xc2\xb7 shift + scroll moves along \xc2\xb7 double-click the scroll bar: the whole sample",
             "파형: 스크롤이나 핀치로 확대 \xc2\xb7 Shift + 스크롤로 옆으로 \xc2\xb7 스크롤 막대를 두 번 클릭: 샘플 전체");
        add ("keys mode: drag along the keys for a run \xc2\xb7 scroll moves along \xc2\xb7 cmd + scroll or pinch zooms",
             "건반 모드: 건반을 따라 끌면 연달아 침 \xc2\xb7 스크롤로 옆으로 \xc2\xb7 Cmd + 스크롤이나 핀치로 확대");
        add ("right-click any knob, switch, key or choice: MIDI learn (and its menu) \xc2\xb7 MIDI-learned notes win over every key zone",
             "노브, 스위치, 키, 고르기를 오른쪽 클릭: MIDI 지정(과 메뉴) \xc2\xb7 MIDI로 지정한 음은 다른 건반 구역보다 먼저");
        // (0.6.4) an empty flipper's card
        add ("mode|chop", "찹");
        add ("Select Chop for this track. The dot marks which mode receives MIDI notes.",
             "이 트랙을 찹 모드로 바꿔요. 점이 켜진 모드가 MIDI 노트를 받아요.");
        add ("Select Drum for this track. The dot marks which mode receives MIDI notes.",
             "이 트랙을 드럼 모드로 바꿔요. 점이 켜진 모드가 MIDI 노트를 받아요.");
        add ("start / cut", "시작 / 자르기");
        add ("chop range", "찹 범위");
        add ("64 slices (C3)", "64개 슬라이스 (C3)");
        add ("128 slices (C-2)", "128개 슬라이스 (C-2)");
        add ("Extended Chop uses MIDI notes 0–127 on one channel. Note shortcuts and white-key mapping pause in this range.",
             "확장 찹은 한 채널에서 MIDI 노트 0–127을 써요. 이때는 노트 단축키와 흰건반 매핑이 잠시 꺼져요.");
        add ("Choose Chop or Drum for each track. Drum always starts at C3 (MIDI 60).",
             "트랙마다 찹과 드럼 중 하나를 골라 주세요. 드럼은 항상 C3(MIDI 60)에서 시작해요.");
        add ("Choose one mode per track. Add another Flipper to use both.",
             "트랙마다 한 모드를 선택하세요. 둘 다 쓰려면 다른 트랙에 Flipper를 추가하세요.");
        add ("Drum mode plays cells 1–16 from C3 (MIDI 60). Drop samples onto the cells. Enable outputs 2–16 in the DAW for multi-output. Output 1 carries echo and space sends.",
             "드럼 모드에서는 C3(MIDI 60)부터 셀 1–16을 연주해요. 셀에 샘플을 끌어다 놓으세요. 멀티 출력을 쓰려면 DAW에서 출력 2–16을 켜세요. 에코와 스페이스 센드는 출력 1로 나가요.");
        add ("drop a sample to chop", "찹할 샘플을 여기에 끌어다 놓으세요");  // (0.7.2, #30: one way to ask)
        add ("or click to pick a file", "또는 눌러서 파일 고르기");
        add ("make a drum kit", "드럼 킷 만들기");
        add ("16 cells: drop one-shots, play them from %s", "셀 16개: 원샷을 놓고 %s부터 쳐요");
        add ("stereo", "스테레오");
        add ("mono", "모노");
        add ("sample is", "샘플 종류");
        add ("one-shot", "원샷");
        add ("loop", "루프");
        add ("original tempo", "원본 템포");
        add ("detected", "감지된 키");
        // key detection (0.5.0): the chip, its menu and its tip
        add ("by hand", "직접 고른 키");
        add ("best guess", "가장 그럴듯한 키");
        add ("set by hand", "직접 고르기");
        add ("detect again", "다시 감지하기");
        add ("finding the key...", "키를 찾는 중...");
        add ("no key found", "찾은 키 없음");
        add ("click: other keys \xc2\xb7 set by hand", "클릭: 다른 키 \xc2\xb7 직접 고르기");
        add ("<b>detected</b> the key of the range from S to E: as recorded \xe2\x86\x92 as it sounds with Tune. "
             "<b>\xe2\x88\x92" "22 ct</b> how far it sits from standard tuning (A = 440 Hz). <b>click</b> for other guesses, to "
             "set the key by hand or to detect again.",
             "<b>감지된 키</b> S부터 E까지 범위의 키예요. 녹음된 키 \xe2\x86\x92 튠을 적용한 지금 키. "
             "<b>\xe2\x88\x92" "22 ct</b> 표준 음높이(A = 440 Hz)에서 벗어난 만큼이에요. <b>클릭</b>하면 다른 후보, 직접 고르기, "
             "다시 감지하기가 나와요.");
        add ("tempo from the length", "길이로 찾은 템포");
        add ("tempo from the file name", "파일 이름의 템포");
        add ("no tempo (one-shot)", "템포 없음 (원샷)");
        add ("bars", "마디");
        add ("bar", "마디");

        // row 2: the sound
        add ("mode", "모드");
        add ("keep tempo", "템포 유지");
        add ("repitch", "리피치");
        add ("use DAW tempo", "DAW 템포 넣기");  // (0.7.2, #39) the repitch row's key: fills the tempo to match
        add ("engine", "엔진");
        add ("stretch", "스트레치");
        add ("crisp", "또렷하게");  // (0.7.2: the stretch's switch, by what it does; "drums" was the drum tab's word too)
        add ("clean", "clean");
        add ("the sample as it is", "샘플 그대로");
        add ("tight and warm · late-80s · 12-bit · 40 kHz", "단단하고 따뜻하게 · 80년대 후반 · 12비트 · 40 kHz");
        add ("gritty and dark · late-80s · 12-bit · 26 kHz", "거칠고 어둡게 · 80년대 후반 · 12비트 · 26 kHz");
        add ("soft and muffled · early-90s console · 4-bit · 32 kHz", "부드럽고 먹먹하게 · 90년대 초 게임기 · 4비트 · 32 kHz");
        // black's options (0.3.0)
        add ("filter", "필터");
        add ("none", "없음");
        add ("bright", "밝게");
        add ("dark", "어둡게");
        add ("moving", "움직이게");
        // what each filter does, and which of the machine's outputs it is (0.4.1: bright and dark both read "fixed
        // filter" before; 레네 asked what the difference was)
        add ("none: the raw outputs, all the grit up top (the machine's outputs 7–8)",
             "없음: 필터 없이 고음의 거친 맛까지 그대로 (7–8번 출력)");
        // (0.5.0: the circuit's outputs 6 and 3, -3 dB at 13.1 and 7.9 kHz)
        add ("bright: a high fixed filter near 13 kHz trims only the harsh top (output 6)",
             "밝게: 13 kHz쯤에 고정된 필터가 쨍한 끝만 다듬어요 (6번 출력)");
        add ("dark: a lower fixed filter near 8 kHz, warm and round (output 3)", "어둡게: 8 kHz쯤에 고정된 낮은 필터, 따뜻하고 둥글게 (3번 출력)");
        // (0.7.0, 레네) bright and dark's second step (the circuit's outputs 5 and 4, -3 dB at 11.6 and 9.6 kHz)
        add ("a little less bright: a fixed filter near 11.6 kHz, a touch softer (output 5)", "조금 덜 밝게: 11.6 kHz쯤에 고정된 필터, 조금 더 부드럽게 (5번 출력)");
        add ("a little less dark: a fixed filter near 9.6 kHz, between dark and bright (output 4)", "조금 덜 어둡게: 9.6 kHz쯤에 고정된 필터, 어둡게와 밝게 사이 (4번 출력)");
        add ("bright \xc2\xb7 13.1 kHz (output 6) \xe2\x80\x94 click again for 11.6 kHz", "밝게 \xc2\xb7 13.1 kHz (6번 출력) \xe2\x80\x94 한 번 더 누르면 11.6 kHz");
        add ("a little less bright \xc2\xb7 11.6 kHz (output 5) \xe2\x80\x94 click again for 13.1 kHz", "조금 덜 밝게 \xc2\xb7 11.6 kHz (5번 출력) \xe2\x80\x94 한 번 더 누르면 13.1 kHz");
        add ("dark \xc2\xb7 7.9 kHz (output 3) \xe2\x80\x94 click again for 9.6 kHz", "어둡게 \xc2\xb7 7.9 kHz (3번 출력) \xe2\x80\x94 한 번 더 누르면 9.6 kHz");
        add ("a little less dark \xc2\xb7 9.6 kHz (output 4) \xe2\x80\x94 click again for 7.9 kHz", "조금 덜 어둡게 \xc2\xb7 9.6 kHz (4번 출력) \xe2\x80\x94 한 번 더 누르면 7.9 kHz");
        add ("bright and dark: click the picked one again for its second step", "밝게·어둡게: 고른 걸 한 번 더 누르면 두 번째 단계로 바뀌어요");
        add ("moving: opens wide on every hit, then closes as the sound rings (outputs 1–2)",
             "움직이게: 칠 때마다 활짝 열렸다가 소리가 이어지며 닫혀요 (1–2번 출력)");
        add ("drive", "드라이브");
        add ("down: grainier", "낮추면: 더 거칠게");
        add ("up: hotter, the top clips hard", "높이면: 뜨겁게, 넘치는 끝은 딱 잘려요");
        // grey's and purple's options
        add ("louder hits the 12-bit steps harder", "세게 넣을수록 12비트 계단이 거칠어져요");
        add ("clarity", "선명도");
        add ("clear", "선명");
        add ("normal", "보통");
        add ("muffled", "먹먹");
        // the rate each clarity keeps the sample at (0.4.1: one line for the picked one, not one for all three)
        add ("clear: kept at 32 kHz, bright and crisp", "선명: 32 kHz로 담아 밝고 또렷하게");
        add ("normal: kept at 16 kHz, the console's own sound", "보통: 16 kHz로 담아 게임기 소리 그대로");
        add ("muffled: kept at 8 kHz, as if under a blanket", "먹먹: 8 kHz로 담아 담요를 덮은 듯");
        // the record speed under every machine (0.5.0): normal, 45, 78 (the numbers the same in both languages)
        add ("record speed", "판 속도");
        add ("platter speed", "플래터 속도");  // (0.6.4) the platter's push, not the engine's record speed
        // black's melody pitch beside it (0.5.0)
        add ("melody pitch", "멜로디 음높이");  // (0.7.2, #28: one word, the slice knob's)
        add ("exact", "정확히");
        add ("like 1200", "1200처럼");
        add ("1200's range", "1200 음역만");
        add ("key", "키");
        add ("tune", "튠");
        add ("Tune the whole sample.", "샘플 전체의 음높이를 조절해요.");
        add ("Pitch offset for the selected slices.", "선택한 슬라이스의 음높이를 전체 튠에서 더 올리거나 내려요.");
        add ("Click to type BPM. Drag up or down. Hold Shift for fine adjustment.", "클릭하면 BPM을 입력해요. 위아래로 끌어서 조절하고 Shift를 누르면 미세 조정해요.");
        add ("Tune once to %s BPM. Pitch and speed change together.", "%s BPM에 한 번 맞춰요. 음높이와 속도가 함께 바뀌어요.");
        add ("restore detected tempo", "처음 감지한 템포로 복원");
        add ("tune to BPM...", "목표 BPM에 맞추기...");
        add ("re-chop to this tempo", "이 템포로 다시 자르기");
        add ("apply", "적용");
        add ("Repitch changes Tune to reach this tempo. The source BPM stays the same.", "목표 템포에 맞춰 튠을 조절해요. 원본 BPM은 유지돼요.");
        add ("Choose a tempo within two octaves of the original, at least 20 BPM.", "원본의 ¼배부터 4배 사이에서 20 BPM 이상을 입력해 주세요.");
        add ("speed", "속도");
        add ("follow DAW tempo", "DAW 템포 따라가기");
        add ("target BPM", "목표 BPM");
        add ("match a tempo", "템포에 맞추기");
        add ("DAW tempo", "DAW 템포");

        // the chop bar
        add ("chop by", "자르는 방법");
        add ("auto", "오토");
        add ("grid", "그리드");
        add ("lazy", "레이지");
        add ("slices", "슬라이스 개수");
        add ("No BPM · %d equal parts", "BPM 없음 · %d등분");
        add ("Keeps locked and skipped slices. Replaces other cuts.", "잠금·스킵 구간은 그대로 두고 나머지만 다시 잘라요.");
        add ("re-chop", "다시 자르기");
        add ("magnet", "자석");
        add ("random", "랜덤");
        // the dice chop (0.5.0)
        add ("dice", "주사위");
        add ("click: roll \xc2\xb7 drag: how wild", "클릭: 굴리기 \xc2\xb7 끌기: 카오스 정하기");
        add ("<b>dice</b> a new chop with as many slices; locked markers and skipped slices stay. <b>click</b> rolls; "
             "<b>drag</b> farther for wilder: 1 pip keeps to the strongest hits, 6 cut anywhere. Undo goes back.",
             "<b>주사위</b> 슬라이스 개수는 그대로 두고 새로 잘라요. 잠근 마커와 스킵한 슬라이스는 그대로예요. <b>클릭</b>하면 굴려요. <b>멀리 끌수록</b> 더 제멋대로: 눈 1개는 가장 센 타격에서만, 6개는 아무 데서나 잘라요. 되돌리기로 돌아가요.");
        add ("start", "시작");
        add ("one-key", "원버튼");
        add ("grid mode|beat", "박자");
        add ("split", "등분");
        add ("replay", "다시 듣기");
        add ("lazy keys", "레이지 찹 키 안내");
        add ("lazy chop|finish", "완료");
        add ("%1 start / restart   |   %2 first cut", "%1 시작 / 다시 듣기   |   %2 첫 컷");
        add ("next cut", "다음 컷");
        add ("undo cut", "컷 취소");
        add ("master volume", "마스터 볼륨");
        add ("save flip (sample + kit)", "플립 저장 (샘플과 킷)");
        add ("save kit only...", "킷만 저장...");
        add ("edit cell %d", "편집 셀 %d");
        add ("melody envelope", "멜로디 엔벌로프");
        add ("use envelope", "엔벌로프 켜기");
        add ("Attack", "어택");
        add ("Decay", "디케이");
        add ("Sustain", "서스테인");
        add ("Release", "릴리즈");
        add ("pad %d", "패드 %d");
        add ("slice at note intervals", "음표 길이에 맞춰 자르기");
        add ("divide the range equally", "현재 범위를 균등하게 자르기");
        add ("one key cuts; two keys replay and undo", "한 키로 자르고, 두 키로 다시 듣기와 컷 취소");
        add ("cut in order, replay individual slices", "순서대로 자르고, 한 조각씩 다시 듣기");
        add ("%1 start / cut   |   %2 replay   |   %3 undo cut", "%1 시작·자르기   |   %2 다시 듣기   |   %3 컷 취소");
        add ("%1 start   |   next pad cuts   |   earlier pads play one slice", "%1 시작   |   다음 패드로 자르기   |   이전 패드는 한 조각만 재생");
        add ("arm with Start. %1 starts and cuts. %2 plays from the last cut. %3 removes the last cut and plays from the previous one. Finish keeps your slices.",
             "시작을 눌러 준비해요. %1로 재생을 시작하고 잘라요. %2로 마지막 컷부터 다시 들어요. %3으로 마지막 컷을 지우고 직전 컷부터 재생해요. 완료를 누르면 자른 슬라이스로 연주할 수 있어요.");
        add ("Press Start, then %1 to play. Cut with %2, %3 and the next pads in order. Earlier pads play one slice each. Replay the last pad to resume cutting. Finish keeps your slices.",
             "시작을 누른 뒤 %1으로 재생하고 %2, %3 순서로 잘라요. 이전 패드는 해당 구간만 재생해요. 계속 자르려면 마지막 패드를 다시 누르세요. 완료를 누르면 컷을 남겨요.");
        add ("<b>auto</b> cuts at hits<br><b>grid</b> cuts by beat or equal parts<br><b>lazy</b> cuts as you play",
             "<b>자동</b>은 타격점에 맞춰 자르기<br><b>그리드</b>는 박자에 맞춰 자르거나 등분<br><b>레이지</b>는 들으면서 자르기");
        add ("start (samples)", "시작 (샘플)");
        add ("sample gain", "샘플 게인");  // (0.7.2, #60)  // (0.7.2, #41)
        add ("end (samples)", "끝 (샘플)");
        add ("stop", "멈춤");
        add ("%d slices", "슬라이스 %d개");
        add ("1 slice", "슬라이스 1개");
        add ("max", "최대");
        add ("double-click: add or remove a marker", "두 번 클릭: 마커 넣기·빼기");
        add ("right-click: skip a slice", "오른쪽 클릭: 슬라이스 스킵");

        // the drawer
        add ("apply to", "적용");  // the knobs change: this slice | all slices (레네: not "edit")
        add ("slice %d", "슬라이스 %d");
        add ("no slices", "슬라이스 없음");
        add ("no slices, every slice is skipped", "슬라이스 없음, 모든 슬라이스를 스킵함");
        add ("all slices", "모든 슬라이스");
        add ("all", "모두");
        add ("drawer|all", "전체");  // (0.7.2, #15) the drawer's seg: one word in every skin and width
        add ("pitch", "음높이");
        add ("reverse", "리버스");
        add ("fade in", "페이드인");
        add ("fade out", "페이드아웃");
        add ("skip", "스킵");  // skip this slice (its caption went into the tip, 0.4.1); slice everywhere (레네: not "part")

        // row 3: play
        add ("play", "치기");
        add ("play as", "연주 방법");
        add ("pads", "패드");
        add ("melody", "멜로디");
        add ("pages", "페이지");
        add ("scale", "스케일");
        add ("octave", "옥타브");
        add ("root", "원키");  // melody mode: the key that plays the slice as it is
        add ("drag up or down, double-click to type", "위아래로 드래그 · 더블 클릭해 직접 입력");
        add ("drag up or down, or scroll by semitone<br>hold shift to move by octaves<br>double-click to type a note or MIDI number",
             "위아래로 드래그하거나 휠을 돌려 반음씩 바꿔요<br>Shift를 누르면 옥타브씩 움직여요<br>더블 클릭해 음이름이나 MIDI 번호를 입력해요");
        add ("make %s the root", "%s 키를 원키로");
        add ("chop to MIDI", "찹을 MIDI로");  // the chop in its order as a MIDI clip to drag out (레네: not "drag MIDI")
        // chop to MIDI (0.5.0): a drag onto a DAW track; a click says so and offers the file
        add ("drag it onto a DAW track \xc2\xb7 click: save as a file", "끌어서 DAW 트랙에 놓기 \xc2\xb7 클릭: 파일로 저장");
        add ("<b>chop to MIDI</b> the chop as a MIDI clip: <b>drag</b> the key onto a DAW track and each slice plays where "
             "the loop reaches it (pad 1's note and up). <b>click</b> to save it as a file.",
             "<b>찹을 MIDI로</b> 지금 찹을 MIDI 클립으로 만들어요. <b>끌어서</b> DAW 트랙에 놓으면 슬라이스마다 루프와 같은 자리에서 울려요 (패드 1 음부터). <b>클릭</b>하면 파일로 저장할 수 있어요.");
        add ("drag it onto a DAW track", "끌어서 DAW 트랙에 놓으세요");
        add ("save as a MIDI file...", "MIDI 파일로 저장...");
        add ("save the chop as a MIDI file", "찹을 MIDI 파일로 저장");
        add ("the MIDI file could not be saved", "MIDI 파일을 저장하지 못했어요");
        add ("drag failed. click chop to MIDI to save the file.", "드래그를 시작하지 못했어요. 찹을 MIDI로 버튼을 클릭하면 파일로 저장할 수 있어요.");
        add ("voices", "보이스");
        add ("poly", "폴리");
        add ("playback", "재생");
        add ("playback|hold", "홀드");
        add ("playback|trigger", "트리거");
        add ("while held", "누르는 동안");
        add ("chromatic", "크로매틱");
        add ("major", "메이저");
        add ("minor", "마이너");
        add ("dorian", "도리안");
        add ("phrygian", "프리지안");
        add ("mixolydian", "믹솔리디안");
        add ("harmonic minor", "하모닉 마이너");
        add ("major pentatonic", "메이저 펜타토닉");
        add ("minor pentatonic", "마이너 펜타토닉");
        add ("scale on", "스케일 배치");
        add ("white keys", "흰 건반");
        add ("every key (pads)", "모든 건반 (패드)");

        // footer
        add ("slice", "슬라이스");
        add ("footer|as it is", "원래 소리");  // (0.7.2: its own context; the channels' "as it is" is 원래 소리 그대로)

        // settings (0.2.6: a window of its own)
        add ("how it looks", "보이는 모습");
        add ("pads on a page", "한 페이지 패드");
        add ("the MIDI note of pad 1 (C3 by default) \xc2\xb7 shift-click: an octave",
             "패드 1의 MIDI 음 (기본 C3) \xc2\xb7 Shift + 클릭: 한 옥타브씩");
        add ("playing", "연주");
        add ("always full", "늘 같게");
        add ("as played", "그대로");
        add ("soft", "부드럽게");
        add ("hard", "세게");
        add ("soft: light hits come out louder \xc2\xb7 hard: only hard hits are loud \xc2\xb7 always full: every hit the same",
             "부드럽게: 살살 쳐도 크게 \xc2\xb7 세게: 세게 쳐야 크게 \xc2\xb7 늘 같게: 어떻게 쳐도 같은 크기");
        add ("this project", "이 프로젝트");
        add ("language", "언어");
        add ("window size", "창 크기");
        add ("velocity", "벨로시티");
        add ("on", "켬");
        add ("off", "끔");
        add ("pad colors", "패드 색");
        add ("by sound", "소리 따라");
        add ("16 colors", "16색");
        add ("visualizer", "비주얼라이저");  // (0.7.3, 레네: the header's animation; only the koi look is a pond)
        // (after 0.7.3, 레네) the flipper folder: recordings, flips and kits in one place, this computer's
        add ("files", "파일");
        add ("flipper folder", "flipper 폴더");
        add ("change\xe2\x80\xa6", "바꾸기\xe2\x80\xa6");
        add ("back to default", "기본으로");
        add ("show in Finder", "Finder에서 보기");
        add ("show in Explorer", "탐색기에서 보기");
        add ("the flipper folder", "flipper 폴더");
        add ("recordings, flips, kits and FX presets are kept here (recorded, flips, kits, fx) \xc2\xb7 one folder for every flipper on this computer",
             "녹음, 플립, 킷과 FX 프리셋을 여기에 저장해요(recorded, flips, kits, fx 폴더) \xc2\xb7 이 컴퓨터의 모든 flipper가 같은 폴더를 써요");
        add ("this folder can't be written now (a drive not connected?): flipper saves to the default folder until it can",
             "지금 이 폴더에 쓸 수 없어요(드라이브가 빠졌나요?). 쓸 수 있을 때까지 기본 폴더에 저장해요");
        add ("move the %d files from the old folder to the new one?", "기존 파일 %d개를 새 폴더로 옮길까요?");
        add ("move", "옮기기");
        add ("leave them", "그대로 두기");
        add ("%1 of %2 moved. %3 could not move: it and the rest stay in the old folder.",
             "%2개 가운데 %1개를 옮겼어요. %3 파일을 옮기지 못해서, 그 파일과 나머지는 예전 폴더에 그대로 있어요.");
        add ("skin", "스킨");
        add ("follows the engine", "엔진 따라");
        add ("always clean", "늘 버터");
        // (after 0.7.3, 레네) the skin row's five: English short (under "skin"), Korean as briefed, the skins' names in English
        add ("skin|follow engine", "엔진 따라");
        add ("skin|clean", "clean");
        add ("skin|m60", "m60");
        add ("skin|1200", "1200");
        add ("skin|spc", "spc");
        add ("skin|sfc", "sfc");
        add ("skin|e16+", "e16+");
        add ("down: grainier \xc2\xb7 up: hotter, hard clip", "내리면 거칠게 · 올리면 윗부분 하드 클립");
        add ("down: grainier \xc2\xb7 up: harder 12-bit crunch", "내리면 거칠게 · 올리면 12비트 펀치");
        add ("down: grainier \xc2\xb7 up: hotter chip clip", "내리면 거칠게 · 올리면 칩 포화 클립");
        add ("down: thinner \xc2\xb7 up: warm 16-bit preamp punch", "내리면 얇게 · 올리면 16비트 프리앰프 펀치");
        add ("punchy and bright \xc2\xb7 early-90s \xc2\xb7 16-bit \xc2\xb7 30 kHz", "탄탄하고 선명하게 · 90년대 초 · 16비트 · 30 kHz");
        add ("sample rate", "샘플레이트");
        add ("4-pole filter", "4폴 필터");
        add ("warm", "따뜻하게");
        add ("44.6 kHz: crisp studio workstation punch, wide top end", "44.6 kHz: 선명하고 넓은 스튜디오 워크스테이션 사운드");
        add ("29.8 kHz: classic early-90s sweet spot, glossy mids and weight", "29.8 kHz: 90년대 클래식 황금비율, 탄탄한 중저음과 찰진 질감");
        add ("22.3 kHz: bright glassy aliasing shimmer when pitched down", "22.3 kHz: 피치를 내릴수록 살아나는 유리알 같은 에일리어싱 질감");
        add ("11.2 kHz: crunchy lo-fi chop grit with tight linear edge", "11.2 kHz: 거칠고 단단한 로우파이 찹 사운드");
        add ("up: warm 16-bit preamp punch before the converter", "올리면 컨버터 앞단에서 16비트 프리앰프 펀치감이 살아나요");
        add ("<b>4-pole filter</b> per-voice digital K1/K2 filter: open, warm LP, punch LP+HP, or dark LP",
             "<b>4폴 필터</b> 보이스별 디지털 K1/K2 필터예요. 열림, 따뜻한 LP, 펀치(LP+HP), 어두운 LP 중 고를 수 있어요");
        add ("spc palette", "spc 배색");
        add ("US (violet)", "미국 (보라)");
        add ("JP \xc2\xb7 SFC (4-color)", "일본 · SFC (4색)");
        add ("available with follow engine or the spc skin", "스킨을 엔진 따라 또는 spc로 설정하면 쓸 수 있어요");
        add ("kept: the window keeps that skin whatever the engine plays (m60's look with 1200's sound, say); follow engine: each engine its own",
             "특정 스킨: 엔진을 바꿔도 창은 고른 스킨 그대로예요(m60 모습에 1200 소리처럼). 엔진 따라: 엔진마다 제 스킨");
        // (after 0.7.2, 레네: "세라토샘플처럼") the waveform follows the playhead when zoomed
        add ("follow the playhead when zoomed", "확대하면 플레이헤드 따라가기");
        add ("zoomed in, the view moves with the slice or the preview playing \xc2\xb7 a scroll, the wheel or a click pauses it until the next hit",
             "확대했을 때 재생 중인 슬라이스나 미리듣기를 화면이 따라가요 \xc2\xb7 스크롤, 휠, 클릭을 하면 멈추고, 다음에 칠 때 다시 따라가요");
        add ("paper", "종이 꽃가루");
        add ("strings", "줄 울림");
        add ("koi", "잉어 연못");
        add ("ink", "먹물 마블링");
        // (0.7.2, #56) the settings' row: one word each, so it stays in the name column; the note says them whole
        add ("pond|paper", "종이");
        add ("pond|strings", "줄");
        add ("pond|koi", "잉어");
        add ("pond|ink", "먹물");
        add ("pond|scope", "스코프");
        add ("pond|spectrum", "스펙트럼");
        add ("recent flips", "최근 플립");
        add ("the visualizer in the header answers every hit that plays \xc2\xb7 a click on it: the next look (paper confetti, plucked strings, a koi pond, marbled ink, stereo scope, spectrum)",
             "헤더의 비주얼라이저는 소리가 울릴 때마다 움직여요 \xc2\xb7 누르면 다른 모습으로 바뀌어요 (종이 꽃가루, 줄 울림, 잉어 연못, 먹물, 스테레오 스코프, 스펙트럼)");
        add ("the visualizer answers every hit that plays. <b>click</b> it for the next look",
             "비주얼라이저는 소리가 울릴 때마다 움직여요. <b>누르면</b> 다른 모습으로 바뀌어요");
        add ("pad 1 note", "패드 1 음");  // 0.5.0 (was "slice 1 note"): the note of the bottom-left pad
        add ("listen", "듣기");
        add ("the MIDI note of pad 1 (C3 by default) \xc2\xb7 shift-click: an octave \xc2\xb7 listen: the next note played",
             "패드 1의 MIDI 음 (기본 C3) \xc2\xb7 Shift + 클릭: 한 옥타브씩 \xc2\xb7 듣기: 다음에 치는 음으로");
        add ("slice end", "슬라이스 끝");
        add ("this slice only", "이 슬라이스만");
        add ("link to next slice", "다음 슬라이스와 붙이기");
        add ("link to next slice: the end knob moves the next slice's start with it", "다음 슬라이스와 붙이기: 끝 노브가 다음 슬라이스의 시작도 같이 옮겨요");
        add ("compare A | B", "A | B 비교");
        add ("keep two settings and switch between them to hear the difference", "두 가지 설정을 저장해 두고 바꿔 들어 봐요");  // (0.7.2, #31)
        add ("copy A to B", "A를 B로 복사");
        add ("copy B to A", "B를 A로 복사");

        // the waveform and the pads
        add ("delete the selected markers", "고른 마커 삭제");
        add ("delete marker", "마커 삭제");
        add ("unlock marker", "마커 잠금 풀기");
        add ("lock marker (stays when chopping again)", "마커 잠그기 (다시 잘라도 남음)");
        add ("add a marker here", "여기에 마커 추가");
        add ("range starts here", "범위 시작을 여기로");
        add ("range ends here", "범위 끝을 여기로");
        add ("range: the whole sample", "범위: 샘플 전체");
        add ("zoom to fit", "전체 보기");
        add ("skip this slice", "이 슬라이스 스킵");
        add ("bring this slice back", "이 슬라이스 되살리기");
        add ("rev", "리버스");  // a pad's short tag, like st and dB beside it (the mock keeps it on Korean pads)

        // errors
        add ("this file type can't be read", "이 파일 형식은 읽을 수 없어요");
        add ("the file was not found", "파일을 찾을 수 없어요");
        add ("the file is empty", "파일이 비어 있어요");
        add ("files longer than 10 minutes can't be loaded yet", "10분보다 긴 파일은 아직 불러올 수 없어요");
        add ("this file has no usable sample rate", "이 파일의 샘플 레이트를 쓸 수 없어요");
        add ("the file could not be read to the end", "파일을 끝까지 읽지 못했어요");
        add ("the stored sample is damaged", "저장된 샘플이 손상됐어요");
        add ("the sample could not be stored", "샘플을 저장하지 못했어요");
        add ("the file is too large for memory", "파일이 너무 커서 메모리에 담지 못했어요");  // (0.7.0 sweep)
        add ("the file could not be read", "파일을 읽지 못했어요");
        add ("the take could not be saved", "녹음본을 저장하지 못했어요");
        add ("the dropped file could not be saved", "끌어 놓은 파일을 저장하지 못했어요");

        // help tips (help on: over the caption they explain)
        add ("<b>drag</b> semitones \xc2\xb7 <b>shift</b> + drag cents<br><b>double-click</b> back to 0 \xc2\xb7 click the number to "
             "type it (-3 20)",
             "<b>끌기</b> 반음 \xc2\xb7 <b>Shift</b> + 끌기 센트<br><b>더블클릭</b> 0으로 \xc2\xb7 숫자를 누르면 직접 써 넣어요 (-3 20)");
        add ("<b>shift</b> + drag: cents", "<b>Shift</b> + 끌기: 센트");
        add ("<b>loop</b> has a tempo and can follow the DAW<br><b>one-shot</b> no tempo",
             "<b>루프</b> 템포가 있어 DAW를 따라갈 수 있어요<br><b>원샷</b> 템포가 없어요");
        add ("Source BPM. Click to type or drag vertically. Shift adjusts hundredths. Use the arrow to halve, double or restore the tempo. Existing cuts stay in place.",
             "원본 BPM이에요. 클릭해서 입력하거나 위아래로 끌어요. Shift로 0.01씩 조절해요. 화살표 메뉴에서 절반, 두 배, 처음 값으로 바꿔요. 기존 찹은 유지돼요.");
        add ("<b>repitch</b> speed moves the pitch too, like an old sampler<br><b>keep tempo</b> key and speed move apart",
             "<b>리피치</b> 속도를 바꾸면 음높이도 같이, 옛 샘플러처럼<br><b>템포 유지</b> 키와 속도가 따로 움직여요");
        add ("<b>repitch</b> speed moves the pitch too, like an old sampler<br><b>stretch</b> key and speed move apart (keeps tempo)",
             "<b>리피치</b> 속도를 바꾸면 음높이도 같이, 옛 샘플러처럼<br><b>스트레치</b> 키와 속도가 따로 움직여요 (템포 유지)");
        add ("repitch: speed moves pitch like a classic sampler \xc2\xb7 stretch: key and speed move apart (keeps tempo)",
             "리피치: 옛 샘플러처럼 속도와 음높이가 함께 변화 \xc2\xb7 스트레치: 템포를 유지하며 키와 속도를 따로 조절");
        add ("how keep tempo stretches the sound. <b>crisp</b> keeps every hit sharp: turn it on for beats and drum loops, leave it off for melodies, chords and voices.",
             "템포 유지가 소리를 늘이는 방식이에요. <b>또렷하게</b>를 켜면 타격음이 번지지 않고 또렷해요. 비트와 드럼 루프엔 켜고, 멜로디, 코드, 목소리엔 꺼 두세요.");
        add ("how stretch shapes the sound. <b>crisp</b> keeps every hit sharp: turn it on for beats and drum loops, leave it off for melodies, chords and voices.",
             "스트레치가 소리를 늘이는 방식이에요. <b>또렷하게</b>를 켜면 타격음이 번지지 않고 또렷해요. 비트와 드럼 루프엔 켜고, 멜로디, 코드, 목소리엔 꺼 두세요.");
        add ("crisp: keeps drum hits sharp while stretching (on for beats & drums, off for melodies, chords & vocals)",
             "또렷하게: 스트레치 시 드럼 어택을 선명하게 유지해요 (비트·드럼 루프엔 켜고, 멜로디·코드·보컬엔 꺼 두세요)");
        add ("Pick a sound for repitch, stretch or grain. <b>m60</b> and <b>1200</b> add 12-bit grit, <b>e16+</b> brings 16-bit punch, and <b>spc</b> softens the edges. Each machine has its own controls below the list.",
             "리피치, 스트레치, 그레인에서 쓸 소리를 골라요. <b>m60</b>과 <b>1200</b>은 거친 12비트 질감, <b>e16+</b>는 힘 있는 16비트 소리, <b>spc</b>는 부드러운 질감을 내요. 설정은 목록 아래에 나와요.");
        add ("<b>record speed</b> the old trick of sampling a record faster (45 or 78 instead of 33) and playing it back lower, "
             "to fit longer sounds and get a grittier top end. The key and the tempo stay the same.",
             "<b>판 속도</b> 판을 더 빠르게(33 대신 45나 78로) 돌려 담고 낮춰서 트는 옛 요령이에요. 더 긴 소리가 들어가고 윗소리가 더 거칠어져요. 키와 템포는 그대로예요.");
        add ("<b>melody pitch</b> on 1200: <b>exact</b> keeps notes in tune. <b>like 1200</b> uses the machine’s pitch steps. <b>1200's range</b> uses those steps only from −8 to +7 semitones. Grain keeps its own tuning.",
             "<b>멜로디 음높이</b> 1200에서 <b>정확히</b>는 음을 정확히 맞춰요. <b>1200처럼</b>은 기계의 음높이 단계를 써요. <b>1200 음역만</b>은 −8에서 +7반음까지만 그 단계를 써요. 그레인은 자체 음높이를 유지해요.");
        add ("<b>DAW tempo</b> sets Tune once. To enter another target, use the source BPM menu.",
             "<b>DAW 템포</b>를 누르면 튠을 한 번 맞춰요. 다른 목표 템포는 원본 BPM 메뉴에서 입력해요.");
        add ("<b>auto</b> at every hit · <b>grid</b> on the beat<br><b>lazy</b> start plays it and makes slice 1; any pad or "
             "key cuts the next",
             "<b>오토</b> 타격마다 · <b>그리드</b> 박자마다<br><b>레이지</b> 시작하면 재생되며 1번 슬라이스가 생기고, 아무 패드나 건반을 치면 다음 슬라이스");
        add ("<b>%s</b> the knobs change this slice<br><b>all</b> they change every slice at once<br>"
             "<b>shift</b> + click pads: a range \xc2\xb7 <b>cmd</b> + click: one more",
             "<b>%s</b> 노브가 이 슬라이스만 바꿔요<br><b>전체</b> 모든 슬라이스를 한꺼번에 바꿔요<br><b>Shift</b> + 클릭 여러 슬라이스 한 번에 · <b>Cmd</b> + 클릭 하나씩 더하기");
        add ("<b>skip</b> this slice never plays and leaves the pads; the pads after it move up. Right-click on the waveform "
             "does the same.",
             "<b>스킵</b> 이 슬라이스는 소리가 안 나고 패드에서 빠져요. 뒤 패드가 앞으로 당겨져요. 파형에서 오른쪽 클릭도 같아요.");
        add ("<b>pads</b> one slice per pad<br><b>melody</b> one slice across the keyboard<br><b>scratch</b> each pad scratches its slice on "
             "the record, with the pattern picked in the record row (FX screen). Right-click a pad: its own pattern",
             "<b>패드</b> 패드마다 슬라이스 하나<br><b>멜로디</b> 한 슬라이스를 건반으로<br><b>스크래치</b> 패드를 치면 그 슬라이스를 판에서 스크래치해요. 패턴은 판 줄(fx 화면)의 패턴에서 골라요. 패드에 오른쪽 클릭: 그 패드만의 패턴");
        add ("each page is another set of pads", "페이지마다 다른 패드 묶음이에요");
        add ("<b>mono</b> a new hit cuts the one before<br><b>poly</b> hits ring over each other",
             "<b>모노</b> 새로 치면 앞 소리가 끊겨요<br><b>폴리</b> 앞 소리 위에 겹쳐 울려요");
        add ("<b>hold</b> plays until you let go<br><b>trigger</b> one tap plays the whole slice"
             "<br>in melody, ADSR takes priority when enabled",
             "<b>홀드</b> 누르는 동안 재생해요<br><b>트리거</b> 손을 떼도 슬라이스 끝까지 재생해요"
             "<br>멜로디에서 ADSR을 켜면 엔벌로프가 우선해요");

        // start and end (0.5.0)
        add ("end", "끝");
        add ("<b>start</b> where this slice starts, in samples; the slice before ends there too.<br>"
             "<b>drag</b> up or down, or the wheel \xc2\xb7 <b>shift</b> one sample a step \xc2\xb7 <b>click</b> the number to type it",
             "<b>시작</b> 이 슬라이스가 시작하는 자리(샘플 단위). 앞 슬라이스의 끝도 같이 움직여요.<br><b>위아래로 끌기</b> 또는 휠 · <b>Shift</b> 한 샘플씩 · 숫자를 <b>클릭</b>해 입력");
        add ("<b>end</b> where this slice stops, in samples; the next slice stays (the settings can link them).<br>"
             "<b>drag</b> up or down, or the wheel \xc2\xb7 <b>shift</b> one sample a step \xc2\xb7 <b>click</b> the number to type it",
             "<b>끝</b> 이 슬라이스가 멈추는 자리(샘플 단위). 다음 슬라이스는 그대로예요(설정에서 붙일 수 있어요).<br><b>위아래로 끌기</b> 또는 휠 · <b>Shift</b> 한 샘플씩 · 숫자를 <b>클릭</b>해 입력");

        // MIDI learn (0.5.0): the right-click menu, the controls' names, the settings' MIDI rows
        add ("MIDI learn", "MIDI 지정");
        add ("stop learning", "지정 끝내기");
        add ("forget", "지우기");
        add ("forget %s", "%s 지우기");
        add ("slice start", "슬라이스 시작");
        add ("slice pitch", "슬라이스 음높이");
        add ("slice volume", "슬라이스 볼륨");
        add ("lazy start", "레이지 시작");
        add ("chaos", "카오스");
        add ("MIDI knob pickup", "MIDI 노브 잡기");
        add ("jump", "바로");
        add ("catch when passing", "값을 지나갈 때");
        add ("catch when passing: a knob on the controller moves its control once it passes the value on the screen, so the "
             "sound never jumps \xc2\xb7 jump: it moves at once",
             "값을 지나갈 때: 컨트롤러 노브가 화면의 값을 지나가야 움직이기 시작해서 소리가 튀지 않아요 \xc2\xb7 바로: 바로 움직여요");
        add ("8 knob layout", "노브 8개 배치");
        add ("melody attack", "멜로디 어택");
        add ("melody decay", "멜로디 디케이");
        add ("melody sustain", "멜로디 서스테인");
        add ("melody release", "멜로디 릴리스");
        add ("slice filter", "슬라이스 필터");
        add ("previous sample", "이전 샘플");
        add ("next sample", "다음 샘플");
        add ("previous drum sample", "이전 드럼 샘플");
        add ("next drum sample", "다음 드럼 샘플");
        add ("drum reverse", "드럼 역재생");
        add ("8 knobs in a row", "노브 8개 차례로");
        add ("learn 8 knobs", "8개 지정");
        add ("turn the controller's eight knobs one after the other, from the left: they take these in this order. "
             "Click one to change what it moves.",
             "컨트롤러 노브를 왼쪽부터 하나씩 돌리면 이 순서대로 붙어요. 누르면 그 자리에 올 것을 바꿀 수 있어요.");
        add ("nothing learned yet: right-click a knob, a switch, a key or a choice on the screen and pick MIDI learn",
             "아직 지정한 것이 없어요. 화면의 노브, 스위치, 키, 고르기를 오른쪽 클릭하고 MIDI 지정을 누르세요");
        add ("control", "조절");
        add ("channel", "채널");
        add ("knob sends", "노브 값");
        add ("pickup", "잡기");
        add ("ch", "채널");
        add ("a note", "음");
        add ("absolute", "절댓값");
        add ("relative", "상댓값");
        add ("as set above", "위 설정대로");
        add ("picked by hand", "직접 고름");
        add ("found when it was learned", "지정할 때 알아냄");
        add ("the knob sends", "노브가 보내는 값");
        add ("knob %d moves", "%d번 노브가 움직이는 것");
        add ("turn it", "돌리세요");
        add ("a red mark: a pad plays that note too (a learned note never plays a pad) \xc2\xb7 \xe2\x80\xa2 found when it was learned",
             "빨간 표시: 패드도 그 음을 써요 (지정된 음은 패드를 치지 않아요) \xc2\xb7 \xe2\x80\xa2 지정할 때 알아냄");
        add ("new flippers", "새 flipper");
        add ("save as default", "기본으로 저장");
        add ("each project keeps its own MIDI map; a new flipper on this computer starts with the default",
             "MIDI 지정은 프로젝트마다 저장돼요. 이 컴퓨터의 새 flipper는 기본으로 시작해요");
        // the FX screen (0.5.0): the rack's words, the detail rows, the fx pads' drawer and settings, the tips
        add ("filter|open", "열림");  // (0.5.1: its own context; "open" alone is the flips dialog's 열기)
        add ("resonance", "레조넌스");
        add ("snap", "스냅");
        add ("mix", "믹스");
        add ("tone", "톤");
        add ("focus", "포커스");
        add ("variation", "변화량");
        add ("flux", "흔들림");
        add ("rate", "레이트");
        add ("bits", "비트");
        add ("range", "폭");
        add ("decay", "디케이");
        add ("pre-delay", "프리딜레이");
        add ("input", "입력");
        add ("width", "너비");
        add ("output", "출력");
        add ("fx on", "fx 켜기");
        add ("time", "시간");
        add ("repeats", "반복 횟수");
        add ("ladder", "래더");
        add ("first", "맨 앞");
        add ("classic", "클래식");
        add ("feedback", "피드백");
        add ("steps", "스텝");
        add ("smooth", "부드럽게");
        add ("press", "누르기");
        add ("latch", "래치");  // unified Korean term: 래치 (matches toggle & pressTip)
        add ("kicks in", "시작");
        add ("now", "바로");
        add ("beat", "박");
        add ("top row", "윗줄");
        add ("2 rows", "두 줄");
        add ("MIDI notes", "MIDI 음");
        add ("fx pads", "fx 패드");
        add ("rack|bit", "비트");
        add ("rack|lossy", "로시");
        add ("rack|wear", "마모");
        add ("rack|cassette", "카세트");
        add ("rack|vinyl", "LP");
        add ("rack|texture", "질감");
        add ("cassette", "카세트");
        add ("rack|normal", "일반");
        add ("rack|delta", "델타");
        add ("crush mode", "크러시 모드");
        add ("crush output", "크러시 출력");
        add ("print to entire sample", "샘플 전체에 새기기");
        add ("<b>bit</b> reduces rate and depth. <b>lossy</b> strips spectral detail.<br>Light both to run bit first. Click one again to remove it.<br>Use the lamp to bypass crush.",
             "<b>비트</b>는 해상도를 낮추고 <b>로시</b>는 주파수 정보를 덜어내요.<br>두 버튼을 켜면 비트부터 걸려요. 하나를 다시 누르면 빠져요.<br>크러시 전체를 끄려면 램프를 누르세요.");
        add ("<b>normal</b> plays the processed sound.<br><b>delta</b> isolates what lossy removes. Set mix to 100% to hear it alone.",
             "<b>일반</b> 처리된 소리를 들어요.<br><b>델타</b> 로시에서 사라진 소리예요. 믹스를 100%로 올리면 델타만 들려요.");
        add ("print vinyl", "LP 새기기");
        add ("apply to entire sample", "샘플 전체에 적용");
        add ("undo available", "되돌리기 가능");
        add ("vinyl", "LP");
        add ("lossy", "로시");
        add ("delta only", "델타만");
        add ("subtle", "약하게");
        add ("heavy", "강하게");
        add ("print vinyl crackle onto the sample so every slice repeats the same pops. Undo to remove.",
             "샘플에 LP 잡음을 새겨요. 같은 찹을 칠 때마다 같은 위치에서 들려요. 되돌리기로 원래 소리를 복원할 수 있어요.");
        add ("print a degraded copy or just the difference (delta) onto the sample. Undo to restore.",
             "샘플에 로시 질감을 새기거나 원음과의 차이(델타)만 남겨요. 되돌리기로 원래 소리를 복원할 수 있어요.");
        add ("deck|pad mode", "패드 모드");  // (0.7.2, #50: the side column's setting; "fx 패드" are the pads beside it)

        add ("fx pad notes", "fx 패드 음");
        add ("fx pads channel", "fx 패드 채널");
        add ("the 16 fx pads take this note and the 15 above (C1 by default) \xc2\xb7 shift-click: an octave \xc2\xb7 listen: the next note played",
             "fx 패드 16개가 이 음부터 하나씩 받아요 (처음 C1) · Shift-클릭: 한 옥타브 · 듣기: 다음에 치는 음");
        add ("a red mark: slices play some of these notes too (the slice wins) \xc2\xb7 melody mode: the fx pads listen on channel 16",
             "빨간 표시: 슬라이스도 이 음 중 일부를 써요 (슬라이스가 먼저 받아요) · 멜로디 모드: fx 패드는 채널 16에서 받아요");
        add ("top row: 16 fx pads over a row of slices \xc2\xb7 2 rows: bigger fx pads, the slices from a controller",
             "윗줄: fx 패드 16개가 슬라이스 한 줄 위에 · 두 줄: fx 패드를 크게, 슬라이스는 컨트롤러로");
        add ("credits", "만든 이들");
        add ("the effect rack", "FX 랙");
        add ("spc's sound chip model", "spc의 사운드 칩 모델");
        // the MIDI list's names of the rack's controls
        add ("punch", "펀치");
        add ("distort", "디스토션");
        add ("crush", "크러시");
        add ("tape", "테이프");
        add ("chorus", "코러스");
        add ("texture", "질감");
        add ("echo", "에코");
        add ("space", "스페이스");
        add ("fx all", "fx 전체");
        add ("filter on", "필터 켜기");
        add ("punch on", "펀치 켜기");
        add ("distort on", "디스토션 켜기");
        add ("crush on", "크러시 켜기");
        add ("tape on", "테이프 켜기");
        add ("chorus on", "코러스 켜기");
        add ("texture on", "질감 켜기");
        add ("echo on", "에코 켜기");
        add ("space on", "스페이스 켜기");
        add ("filter type", "필터 종류");
        add ("slope", "기울기");
        add ("circuit", "회로");
        add ("place", "필터 자리");
        add ("punch mode", "펀치 모드");
        add ("punch mix", "펀치 믹스");
        add ("distort type", "디스토션 종류");
        add ("distort tone", "디스토션 톤");
        add ("distort mix", "디스토션 믹스");
        add ("distort flux", "디스토션 흔들림");
        add ("steps \xc2\xb7 smooth", "계단 \xc2\xb7 부드럽게");
        add ("crush mix", "크러시 믹스");
        add ("crush flux", "크러시 흔들림");
        add ("tape flux", "테이프 입력 변화");
        add ("chorus speed", "코러스 속도");
        add ("chorus mix", "코러스 믹스");
        add ("texture type", "질감 종류");
        add ("texture tone", "질감 톤");
        add ("texture flux", "질감 변화량");
        add ("echo mode", "에코 모드");
        add ("echo tone", "에코 톤");
        add ("space model", "스페이스 종류");
        add ("space flux", "스페이스 흔들림");
        // the tips
        add ("<b>filter</b> turn up for a darker (LP), thinner (HP) or narrower (BP) sound. At zero, the filter is bypassed.",
             "<b>\xed\x95\x84\xed\x84\xb0</b> 올릴수록 소리가 어두워지거나(LP) 얇아지거나(HP) 좁아져요(BP). 끝까지 내리면 열려서 꺼진 것과 같아요.");
        add ("<b>punch</b> controls peaks and brings out the body of each hit.",
             "<b>펀치</b> 컴프레서예요. 큰 소리와 작은 소리를 가깝게 눌러서 타격이 앞으로 나와요.");
        add ("<b>distort</b> adds harmonics. Choose a distortion type below.",
             "<b>디스토션</b> 소리를 거칠게 찌그러뜨려요. 종류는 아래 줄에서 골라요.");
        add ("<b>crush</b> turn up for more bit reduction, spectral loss or both.",
             "<b>크러시</b> 비트와 로시를 따로 쓰거나 겹쳐요. 올릴수록 거칠어져요.");
        add ("<b>tape</b> turn up the drive for fuller lows and softer peaks.",
             "<b>\xed\x85\x8c\xec\x9d\xb4\xed\x94\x84</b> 테이프를 얼마나 세게 걸지: 저음이 부풀고 고음이 눌리고 끝에 부드러운 클립.");
        add ("<b>chorus</b> blends in gently detuned copies for a wider sound.",
             "<b>\xec\xbd\x94\xeb\x9f\xac\xec\x8a\xa4</b> 살짝 움직이는 소리 몇 개를 겹쳐서 넓고 따뜻하게.");
        add ("<b>texture</b> colors playback. Right-click the waveform to print vinyl or cassette into the sample.",
             "<b>질감</b> 재생 중에 소릿결을 바꿔요. 파형을 우클릭하면 LP나 카세트 질감을 샘플에 새길 수 있어요.");
        add ("<b>echo</b> adds repeats in sync with the beat or at a fixed delay time.",
             "<b>에코</b> 박자에 맞추거나 정해진 시간 간격으로 반복해요.");
        add ("<b>space</b> adds reverb. Choose the space and adjust its decay below.",
             "<b>스페이스</b> 소리 둘레에 방이나 홀을 만들어요. 종류는 아래 줄에서 골라요.");
        add ("<b>click</b> a slot for its knobs below \xc2\xb7 the <b>lamp</b> takes it out (its knob stays) \xc2\xb7 at <b>0</b> it is off and costs nothing",
             "<b>누르면</b> 아래 줄에 그 칸의 노브가 나와요 \xc2\xb7 <b>램프</b>를 끄면 빠져요 (노브 값은 그대로) \xc2\xb7 <b>0</b>이면 꺼져서 계산도 안 해요");
        add ("<b>mix</b> blends the original and processed signals. At 100% you hear only the effect.",
             "<b>믹스</b> 그 칸의 소리와 들어온 소리를 섞어요 (100 %: 그 칸의 소리만)");
        add ("<b>variation</b> adds subtle changes in time with the beat.",
             "<b>\xed\x9d\x94\xeb\x93\xa4\xeb\xa6\xbc</b> 살아 있는 듯 조금씩 달라져요. DAW 박자를 따라가서 바운스해도 들은 그대로 나와요");
        add ("<b>tone</b> darker (-) or brighter (+)", "<b>\xed\x86\xa4</b> 어둡게(-) 또는 밝게(+)");
        add ("<b>LP</b> keeps the lows \xc2\xb7 <b>BP</b> keeps a band in the middle \xc2\xb7 <b>HP</b> keeps the highs",
             "<b>LP</b> 저음을 남겨요 \xc2\xb7 <b>BP</b> 가운데 한 줄기만 \xc2\xb7 <b>HP</b> 고음을 남겨요");
        add ("<b>12 dB</b> a gentle slope \xc2\xb7 <b>24 dB</b> a steep one", "<b>12 dB</b> 완만하게 \xc2\xb7 <b>24 dB</b> 가파르게");
        add ("<b>resonance</b> boosts frequencies near the cutoff.",
             "<b>레조넌스</b> 필터가 자르는 자리를 울려요. 많이 올리면 휘파람 소리가 나요");
        add ("<b>clean</b> filters without saturation<br><b>warm</b> adds saturation, using a ladder for 24 dB LP",
             "<b>투명</b> 포화 없이 걸러요<br><b>온기</b> 포화감을 더해요. LP 24 dB에서는 래더 회로를 써요");
        add ("<b>rack order</b> follows the filter tile as you move it<br><b>after FX</b> filters the entire rack including echo and space, before master",
             "<b>랙 순서</b> 필터를 옮기면 처리 순서도 바뀌어요<br><b>FX 뒤</b> 에코와 스페이스까지 합친 소리를 마스터 직전에 걸러요");
        add ("<b>classic</b> responds to the input level.<br><b>feedback</b> responds to the compressed signal.",
             "<b>클래식</b> 입력 음량에 따라 압축해요.<br><b>피드백</b> 압축한 뒤의 음량에 따라 압축해요.");
        add ("<b>snap</b> turn up for a slower attack to let more of the initial hit through.",
             "<b>스냅</b> 올릴수록 압축이 늦게 걸려 첫 타격이 더 살아나요.");
        add ("<b>soft</b> round, brings the sound forward \xc2\xb7 <b>tube</b> sweet and thick \xc2\xb7 <b>fuzz</b> nearly square \xc2\xb7 <b>clip</b> cuts the peaks "
             "off: hard, loud drums \xc2\xb7 <b>fold</b> folds them back: metallic",
             "<b>소프트</b> 둥글게, 소리가 앞으로 · <b>튜브</b> 달콤하고 두툼하게 · <b>퍼즈</b> 거의 네모로 · <b>클립</b> 넘는 만큼 잘라서 단단하고 큰 드럼 · <b>폴드</b> 넘는 만큼 접어서 금속성으로");
        add ("<b>focus</b> targets a frequency range. Turn off to distort the full signal.", "<b>포커스</b> 이 높이 둘레만 찌그러뜨려요 (끔: 전부)");
        add ("<b>rate</b> turn up to reduce the sample rate.", "<b>레이트</b> 샘플을 줄여요: 올릴수록 거칠게");
        add ("<b>steps</b> hard steps, gritty \xc2\xb7 <b>smooth</b> softer between them",
             "<b>계단</b> 딱딱하게, 거칠게 · <b>부드럽게</b> 계단 사이를 매끄럽게");
        add ("<b>bits</b> lower values add grain and noise.", "<b>\xeb\xb9\x84\xed\x8a\xb8</b> 비트를 줄일수록 거칠고 지글거려요");
        add ("<b>speed</b> how fast the copies move", "<b>\xec\x86\x8d\xeb\x8f\x84</b> 겹친 소리가 움직이는 빠르기");
        add ("<b>range</b> how far they move", "<b>\xed\x8f\xad</b> 얼마나 멀리 움직일지");
        add ("<b>wear</b> roughens transients.<br><b>cassette</b> softens peaks with slight dropouts and hiss.<br><b>vinyl</b> rounds the highs and adds groove noise and crackle.",
             "<b>마모</b> 소리의 첫머리를 거칠게 만들어요.<br><b>카세트</b> 큰 소리를 눌러주고 살짝씩 먹먹해져요.<br><b>LP</b> 고음을 둥글게 다듬고 바늘이 판을 읽는 소리를 더해요.");
        add ("<b>tape</b> warm repeats that wear away \xc2\xb7 <b>digital</b> clean, left and right in turn \xc2\xb7 <b>grain</b> repeats "
             "in small broken pieces \xc2\xb7 <b>chip</b> warm 16-bit console FIR echo",
             "<b>테이프</b> 점점 닳아 가는 따뜻한 되풀이 · <b>디지털</b> 깨끗하게, 왼쪽 오른쪽 번갈아 · <b>그레인</b> 작게 부서진 조각으로 되풀이 · <b>칩</b> 따뜻한 16비트 게임기 FIR 에코");
        add ("<b>time</b> on the DAW's beat (. dotted, T triplet)", "<b>\xec\x8b\x9c\xea\xb0\x84</b> DAW 박자에 맞춰요 (. 점음표, T 셋잇단)");
        add ("<b>repeats</b> how many times it comes back", "<b>반복 횟수</b> 몇 번 돌아올지");
        add ("<b>room</b> a small wooden room · <b>hall</b> a big bright hall · <b>galaxy</b> huge and floating · <b>light</b> light and airy · <b>tiny</b> a tiny space",
             "<b>룸</b> 작은 나무 방 · <b>홀</b> 크고 밝은 홀 · <b>갤럭시</b> 아주 넓고 떠 있는 듯 · <b>라이트</b> 가볍고 산뜻하게 · <b>타이니</b> 아주 작은 공간");
        add ("<b>decay</b> how long the space rings", "<b>디케이</b> 울림이 얼마나 오래 남을지");
        add ("<b>pre-delay</b> a moment before the space starts: the hit stays clear",
             "<b>프리딜레이</b> 울림이 시작하기 전 잠깐: 타격이 또렷하게 남아요");
        add ("<b>stereo</b> how wide the space is (100 %: as it is)", "<b>\xec\x8a\xa4\xed\x85\x8c\xeb\xa0\x88\xec\x98\xa4</b> 울림이 얼마나 넓은지 (100 %: 그대로)");
        add ("<b>input</b> pushes the whole rack harder into a soft clipper", "<b>\xec\x9e\x85\xeb\xa0\xa5</b> 랙 전체를 부드러운 클리퍼에 더 세게 넣어요");
        add ("<b>width</b> 0 % one speaker's worth, 100 % as it is, 200 % wider",
             "<b>너비</b> 0 %는 가운데 하나로, 100 %는 그대로, 200 %는 더 넓게");
        add ("<b>output</b> the rack's level", "<b>\xec\xb6\x9c\xeb\xa0\xa5</b> 랙의 소리 크기");
        add ("<b>while held</b> a pad works while you hold it \xc2\xb7 <b>latch</b> one press turns it on, the next one off",
             "<b>\xeb\x88\x84\xeb\xa5\xb4\xeb\x8a\x94 \xeb\x8f\x99\xec\x95\x88</b> 누르는 동안만 걸려요 \xc2\xb7 <b>래치</b> 한 번 누르면 켜지고 다시 누르면 꺼져요");
        add ("<b>now</b> starts repeats and tape effects immediately. Choose <b>1/16</b> or <b>beat</b> to wait for the next sixteenth note or beat.",
             "<b>바로</b> 반복과 테이프 패드가 바로 시작해요 · <b>1/16</b> · <b>박</b> 다음 칸까지 기다렸다가 시작해요");
        add ("<b>top row</b> 16 fx pads over a row of slices \xc2\xb7 <b>2 rows</b> bigger fx pads with their notes (play the slices from a controller)",
             "<b>윗줄</b> fx 패드 16개가 슬라이스 한 줄 위에 · <b>두 줄</b> fx 패드를 크게, 음 이름까지 (슬라이스는 컨트롤러로 쳐요)");
        add ("the fx pads' MIDI notes: <b>cut</b> takes the first, the others go up from it. A red mark: slices play some of them too (the slice "
             "wins)",
             "fx 패드의 MIDI 음: <b>컷</b>이 첫 음이고 나머지는 하나씩 올라가요. 빨간 표시: 슬라이스도 그 음을 써요 (슬라이스가 먼저 받아요)");
        add ("<b>listen</b> the next note you play becomes cut's", "<b>듣기</b> 다음에 치는 음이 컷 패드의 음이 돼요");
        // the record row (0.5.0 step 6): its words, the MIDI list's, the settings', the tips
        add ("record", "판");
        add ("fader", "페이더");
        add ("curve", "커브");
        add ("sharp", "날카롭게");
        add ("at once", "바로");
        add ("1/%d beat", "1/%d박");
        add ("1 beat", "1박");
        add ("%d beats", "%d박");
        add ("with DAW", "DAW와 같이");
        add ("scratch", "스크래치");
        add ("record start time", "판 시작 시간");
        add ("record stop time", "판 멈춤 시간");
        add ("fader curve", "페이더 커브");
        add ("record play", "판 재생");
        add ("record stop", "판 멈춤");
        add ("platter", "플래터");
        add ("pitch wheel", "피치 휠");
        add ("sensitivity", "감도");
        add ("how strong a hit has to be to start a slice: higher, more slices", "얼마나 센 소리에서 슬라이스를 자를지: 높을수록 슬라이스가 많아요");
        add ("learn one more", "하나 더 지정");
        // (0.7.1 learn sweep) the drum panel's targets (the picked cells), an fx pad, the toggle
        add ("cell volume", "셀 볼륨");
        add ("cell pan", "셀 팬");
        add ("cell pitch", "셀 음높이");
        add ("cell fade in", "셀 페이드 인");
        add ("cell fade out", "셀 페이드 아웃");
        add ("cell engine", "셀 엔진");
        add ("cell filter", "셀 필터");
        add ("cell punch", "셀 펀치");
        add ("cell distort", "셀 디스토션");
        add ("cell crush", "셀 크러시");
        add ("cell tape", "셀 테이프");
        add ("cell echo send", "셀 에코 센드");
        add ("cell space send", "셀 스페이스 센드");
        add ("cell preview", "셀 미리 듣기");
        add ("cell normalize", "셀 노멀라이즈");
        add ("cell truncate", "셀 잘라내기");
        add ("copy chops to pads", "찹을 패드에 복사");
        add ("choke off", "초크 없음");
        add ("choke -", "초크 혼합");
        add ("choke 1", "초크 1");
        add ("choke 2", "초크 2");
        add ("choke 3", "초크 3");
        add ("choke 4", "초크 4");
        add ("replace pads from 1 with up to 16 slices in choke group 1", "1번 패드부터 최대 16개를 슬라이스로 교체하고 초크 그룹 1로 묶어요");
        add ("chop a sample on the sampler screen first.", "샘플러 화면에서 샘플을 먼저 잘라야 가져올 수 있어요.");
        add ("per-slice 1-knob DJ filter: turn left for low-pass, right for high-pass, double-click to reset",
             "슬라이스별 1노브 DJ 필터: 왼쪽은 로우패스(따뜻하게), 오른쪽은 하이패스(가볍게), 더블클릭하면 열림으로 돌아와요");
        add ("<b>filter</b> per-slice 1-knob DJ filter: turn left for low-pass, right for high-pass, double-click to reset to open",
             "<b>필터</b> 슬라이스별 1노브 DJ 필터: 왼쪽은 로우패스(따뜻하게), 오른쪽은 하이패스(가볍게), 더블클릭하면 열림으로 리셋해요");
        add ("rack|chip", "칩");
        add ("chip", "칩");
        add ("choose a preset", "프리셋 선택");
        add ("fx preset", "FX 프리셋");
        add ("my fx", "내 FX");
        add ("save in the FX preset folder", "FX 프리셋을 이 폴더에 저장해요");
        add ("the selected folder is unavailable. saving to the default folder.", "선택한 폴더를 사용할 수 없어 기본 폴더에 저장해요.");
        add ("the FX preset folder is unavailable. check the flipper folder in settings.", "FX 프리셋 폴더를 사용할 수 없어요. 설정에서 flipper 폴더를 확인해 주세요.");
        add ("the FX preset could not be loaded. check the file and try again.", "FX 프리셋을 불러오지 못했어요. 파일을 확인하고 다시 시도해 주세요.");
        add ("the FX preset could not be saved. check the folder and try again.", "FX 프리셋을 저장하지 못했어요. 폴더를 확인하고 다시 시도해 주세요.");
        add ("default (reset)", "기본값 (리셋)");
        add ("full chains", "전체 체인");
        add ("distortion", "디스토션");
        add ("delay / echo", "딜레이 / 에코");
        add ("reverb / space", "리버브 / 스페이스");
        add ("filter & punch", "필터 & 펀치");
        add ("lo-fi & color", "로우파이 & 컬러");
        add ("factory and saved FX rack presets (separate from flips and drum kits)", "플립·드럼 킷과 별도로 FX 랙 설정만 불러오거나 저장해요");
        add ("<b>fx preset</b> factory and saved FX rack presets (separate from flips and drum kits)", "<b>FX 프리셋</b> 기본 프리셋과 내가 저장한 FX 랙 프리셋 (플립·드럼 킷과 별도로 관리해요)");
        add ("save current FX preset...", "현재 FX 프리셋 저장…");
        add ("factory presets", "기본 프리셋");
        add ("saved presets", "내 프리셋");
        add ("glide", "글라이드");
        add ("melody portamento slide time between notes (0 = off)", "멜로디 모드에서 음과 음 사이가 부드럽게 미끄러지는 시간 (0 = 끔)");
        add ("<b>glide</b> melody portamento slide time between notes (0 = off)", "<b>글라이드</b> 멜로디 모드에서 음과 음 사이가 부드럽게 미끄러지는 시간 (0 = 끔)");
        add ("kit", "킷");
        add ("exporting WAV kit…", "WAV 킷 내보내는 중…");
        add ("new kit, open, save or export WAV kit", "새 킷 만들기 · 열기 · 저장 · WAV 킷 내보내기");
        add ("export WAV kit (as heard)\xe2\x80\xa6", "WAV 킷 내보내기 (들리는 그대로)…");
        add ("export WAV kit (with sends)\xe2\x80\xa6", "WAV 킷 내보내기 (센드 포함)…");
        add ("export WAV kit (raw)\xe2\x80\xa6", "WAV 킷 내보내기 (원본 샘플)…");
        add ("previous sample in folder", "같은 폴더의 이전 샘플로 바꿔요");
        add ("next sample in folder", "같은 폴더의 다음 샘플로 바꿔요");
        add ("previous FX preset", "이전 FX 프리셋");
        add ("next FX preset", "다음 FX 프리셋");
        add ("<b>tone</b> shapes the reverb tail: left cuts highs for a dark warm space, right trims lows for airy shimmer",
             "<b>톤</b> 리버브 잔향의 음색을 다듬어요: 왼쪽은 고역을 깎아 따뜻하고 어둡게, 오른쪽은 저역을 정리해 맑고 에어리하게");
        add ("no other audio files in this sample's folder.", "같은 폴더에 다른 오디오 파일이 없어요.");
        add ("mute this pad", "이 패드 뮤트");
        add ("solo this pad", "이 패드 솔로");
        add ("drag up or down to adjust pad gain \xc2\xb7 double-click to reset to 0.0 dB", "위아래로 드래그해 패드 게인 조절 \xc2\xb7 더블클릭하면 0.0 dB 리셋");
        add ("load and chop a sample first", "샘플을 먼저 불러오고 잘라 주세요");
        add ("this cell plays backwards", "이 셀을 거꾸로 재생해요");
        add ("scratch!", "스크래치!");
        add ("fx pad", "fx 패드");
        add ("toggle", "래치");
        add (" (14 bit)", " (14비트)");
        add ("scrub sensitivity", "스크럽 감도");
        add ("pad|reversed", "거꾸로 재생");  // (0.7.1) a pad's reverse mark
        add ("count|slices", "슬라이스");      // (0.7.1) the chop bar's count, folded to its number: its caption
        add ("how many slices", "슬라이스 개수");
        add ("low", "낮게");
        add ("medium", "보통");
        add ("high", "높게");
        add ("how far and how fast the mouse turns the record (shift: fine moves). Only the mouse: a controller keeps its own sensitivity",
             "마우스로 판을 돌릴 때 얼마나 멀리, 얼마나 빨리 도는지 (Shift: 세밀하게). 마우스에만 적용되고, 컨트롤러는 자기 감도를 그대로 써요");
        add ("toggle: press on, press again off", "래치: 한 번 누르면 켜고, 다시 누르면 끄기");
        add ("forget all %d", "%d개 모두 지우기");
        add ("pushes and pulls", "밀고 당기기");
        add ("fine steps", "잘게");
        add ("fader cut-in", "페이더 컷인");
        add ("how far from the closed end the sound comes in: less, and a tiny move of the fader already cuts it in",
             "닫힌 끝에서 소리가 들어오기 시작하는 자리: 짧을수록 페이더를 조금만 움직여도 소리가 들어와요");
        add ("reversed", "반대로");
        add ("normal: open at the left end (the turntable's side), closed at the right. reversed: open at the right end, for those who "
             "scratch the other way round",
             "보통: 왼쪽 끝(턴테이블 쪽)이 열림, 오른쪽 끝이 닫힘. 반대로: 오른쪽 끝이 열림. 반대 방향으로 스크래치하는 분들을 위해");
        add ("<b>XY FX pad</b> pick one of 6 macro programs above, then drag across the pad to morph multiple FX at once (resets cleanly when you let go). <b>hold</b> latches the position \xc2\xb7 <b>reset</b> clears hold and restores the rack",
             "<b>XY FX 패드</b> 위 6가지 매크로 중 하나를 고른 뒤 패드 위를 드래그하면 여러 FX가 한꺼번에 변해요 (손을 떼면 깔끔하게 원복). <b>홀드</b>는 현재 위치를 고정하고, <b>리셋</b>은 홀드를 풀고 FX 랙을 되돌려요");
        add ("<b>play</b> the record plays from the needle, in the sound's mode and engine (keep tempo: on the DAW's tempo)",
             "<b>재생</b> 바늘 자리부터 판을 돌려요. 지금 소리 모드와 엔진 그대로 (템포 유지면 DAW 템포에 맞아요)");
        add ("<b>stop</b> it slows down like a tape and stops, over the stop time", "<b>\xeb\xa9\x88\xec\xb6\xa4</b> 테이프처럼 느려지며 멈춰요. 멈춤 시간에 걸쳐서");
        add ("<b>stop</b> how long the record takes to stop (at once: a quick halt)", "<b>멈춤</b> 판이 멈추는 데 걸리는 시간 (바로: 금방 멈춰요)");
        add ("<b>start</b> how long it takes to reach full speed (at once: on the beat)", "<b>\xec\x8b\x9c\xec\x9e\x91</b> 제 빠르기가 되는 데 걸리는 시간 (바로: 박에 딱 맞게)");
        add ("<b>with DAW</b> the record turns while the DAW plays and stops with it; each start takes the needle back to where you put it. "
             "Off: play and stop alone",
             "<b>DAW\xec\x99\x80 \xea\xb0\x99\xec\x9d\xb4</b> DAW가 재생하는 동안 돌고 같이 멈춰요. 시작할 때마다 바늘이 놓아 둔 자리로 돌아가요. 끄면 재생과 멈춤 버튼으로만 돌아요");
        add ("<b>fader</b> lets the record's sound through: open at the left (the turntable's side), closed at the right (the settings can "
             "swap it). Cut it while you scratch for chirps and transformer sounds",
             "<b>페이더</b> 판 소리를 얼마나 내보낼지: 왼쪽(턴테이블 쪽)이 열림, 오른쪽이 닫힘 (설정에서 바꿀 수 있어요). 스크래치하면서 끊으면 처프와 트랜스포머 소리가 나요");
        add ("<b>curve</b> how the fader opens: <b>smooth</b> for mixing, <b>sharp</b> for scratching (a small move opens it all)",
             "<b>\xec\xbb\xa4\xeb\xb8\x8c</b> 페이더가 열리는 모양: <b>\xeb\xb6\x80\xeb\x93\x9c\xeb\x9f\xbd\xea\xb2\x8c</b> 믹스용, <b>\xeb\x82\xa0\xec\xb9\xb4\xeb\xa1\xad\xea\xb2\x8c</b> 스크래치용 (조금만 밀어도 다 열려요)");
        // scratch patterns (0.5.0 step 7): the record row's picker, its list, a pad's own, the MIDI list's names, the tips
        // (the patterns' names stay English, as on the screen)
        add ("pattern", "패턴");
        add ("length", "길이");
        add ("1 bar", "1마디");
        add ("this pad uses this shape", "이 패드는 이 패턴");
        add ("the record row's (%s)", "판 줄 그대로 (%s)");
        add ("pattern length", "패턴 길이");
        add ("scratch mode", "스크래치 모드");
        add ("<b>pattern</b> sets the scratch shape and length (1/2 beat to 1 bar) for <b>scratch!</b> and the scratch zone keys. Hit harder on MIDI keys to push further",
             "<b>패턴</b> <b>스크래치!</b> 버튼과 스크래치 구역 건반의 스크래치 모양과 길이(1/2박–1마디)를 정해요. MIDI 건반을 세게 칠수록 더 멀리 긁어요");
        add ("<b>baby</b> push the record and pull it back with the fader open: you hear both ways",
             "<b>\xeb\xb2\xa0\xec\x9d\xb4\xeb\xb9\x84</b> 페이더를 연 채로 판을 앞으로 밀고 뒤로 당겨요: 앞뒤 소리가 다 들려요");
        add ("<b>forward</b> the fader is open on the push only: you hear it go forward, the pull goes back in silence",
             "<b>\xed\x8f\xac\xec\x9b\x8c\xeb\x93\x9c</b> 밀 때만 페이더를 열고 당길 때는 닫아요: 앞으로 가는 소리만 또렷하게 들려요");
        add ("<b>chirp</b> the fader shuts just before the push ends and opens again for the end of the pull: short, clipped \"chirps\"",
             "<b>처프</b> 밀기가 끝나기 조금 전에 페이더를 닫고 당기기 끝 무렵에 다시 열어요: 짧게 끊긴 \"첩\" 소리");
        add ("<b>tear</b> the push in two with a stop between, then one pull: two sounds for one push",
             "<b>\xed\x8b\xb0\xec\x96\xb4</b> 밀기를 둘로 나눠 잠깐 멈췄다 다시 밀고, 한 번에 당겨요: 한 번 밀었는데 두 번 들려요");
        add ("<b>transformer</b> a slow, even push and pull while the fader clicks open on every 16th: a robot sound",
             "<b>\xed\x8a\xb8\xeb\x9e\x9c\xec\x8a\xa4\xed\x8f\xac\xeb\xa8\xb8</b> 천천히 고르게 밀고 당기며 페이더를 16분음표마다 톡톡 열어요: 로봇 같은 소리");
        add ("<b>flare</b> the fader open, clicked shut once in the middle of each stroke: two sounds a stroke",
             "<b>\xed\x94\x8c\xeb\xa0\x88\xec\x96\xb4</b> 페이더를 연 채로 밀다가 가운데서 한 번 딸깍 닫아요: 밀 때마다 두 번");
        add ("<b>2-click flare</b> two quick clicks shut in each stroke: three sounds a stroke",
             "<b>2\xed\x81\xb4\xeb\xa6\xad \xed\x94\x8c\xeb\xa0\x88\xec\x96\xb4</b> 한 번 밀 때 두 번 딸깍 닫아요: 밀 때마다 세 번");
        add ("<b>crab</b> four very fast taps open on the push (four fingers on the fader), the pull silent",
             "<b>\xed\x81\xac\xeb\x9e\xa9</b> 밀 때 손가락 넷으로 페이더를 아주 빠르게 네 번 톡톡 열고, 당길 때는 조용해요");
        add ("<b>fx pads</b> <b>teal</b> the tape (stop, back, half, rev) · <b>violet</b> echo and crush · <b>red</b> cut and a 1/16 gate. You can combine effects. The last tape move wins.",
             "<b>fx 패드</b> <b>청록</b> 테이프 (멈춤, 되감기, 반속도, 리버스) · <b>보라</b> 에코와 크러시 · <b>빨강</b> 컷과 16분음표 게이트. 여러 효과를 같이 쓸 수 있어요. 테이프는 마지막에 누른 효과가 우선이에요.");

        // 0.5.1: the rack's names in its own context (the slot's name, its group, its kinds), the fx pads' names, the
        // scratch patterns in the DJs' own words, a parameter's words on a knob; play mode's fx keys, the keyswitches,
        // cue mode
        for (auto [en, ko] : { std::pair { "filter", "필터" }, { "punch", "펀치" }, { "distort", "디스토션" }, { "crush", "크러시" },
                               { "tape", "테이프" }, { "chorus", "코러스" }, { "noise", "노이즈" }, { "echo", "에코" }, { "space", "스페이스" },
                               { "master", "마스터" }, { "soft", "소프트" }, { "tube", "튜브" }, { "fuzz", "퍼즈" }, { "clip", "클립" },
                               { "fold", "폴드" }, { "dust", "더스트" }, { "hiss", "히스" }, { "crackle", "크래클" }, { "digital", "디지털" },
                               { "grain", "그레인" }, { "room", "룸" }, { "hall", "홀" }, { "galaxy", "갤럭시" }, { "light", "라이트" },
                               { "tiny", "타이니" } })
            add ((std::string ("rack|") + en).c_str(), ko);
        for (auto [en, ko] : { std::pair { "basics", "기본" }, { "color", "컬러" }, { "space", "스페이스" }, { "end", "끝" } })
            add ((std::string ("rack group|") + en).c_str(), ko);
        // (0.6.2, the deck page's pads: 에코, 크러시, and the scratch pads 처프, 베이비; 0.7.2, #44: half is 반속도 on its pad (절반 속도
        // drew at 86 - 93 %), 절반 속도 where there is room; 하프 read as the harp)
        for (auto [en, ko] : { std::pair { "cut", "컷" }, { "stop", "멈춤" }, { "back", "되감기" }, { "half", "반속도" }, { "rev", "리버스" },
                               { "echo", "에코" }, { "crush", "크러시" }, { "chirp", "처프" }, { "baby", "베이비" }, { "gate", "게이트" } })
            add ((std::string ("fx pad|") + en).c_str(), ko);
        add ("cut: instant mute kill-switch while held", "컷: 누르는 동안 소리를 즉시 끊는 킬스위치");
        add ("stop: vinyl turntable tape-stop brake", "멈춤: 턴테이블 전원을 끈 듯한 테이프 스톱");
        add ("back: quick DJ tape rewind spinback", "되감기: DJ 스핀백 느낌의 빠른 역재생");
        add ("half: instant half-speed pitch-down", "반속도: 순간적으로 반속도·한 옥타브 다운");
        add ("rev: real-time reverse playback", "리버스: 실시간 거꾸로 재생");
        add ("echo: momentary dub echo throw", "에코: 누르는 순간에만 걸리는 덥 에코 스로우");
        add ("crush: momentary lo-fi bitcrusher", "크러시: 누르는 동안 로우파이 비트크러시");
        add ("gate: rhythmic 1/16th slicer mute-gate", "게이트: 1/16박자 리듬으로 끊어치는 슬라이서 게이트");
        for (auto [en, ko] : { std::pair { "baby", "베이비" }, { "forward", "포워드" }, { "chirp", "처프" }, { "tear", "티어" },
                               { "transformer", "트랜스포머" }, { "flare", "플레어" }, { "2-click flare", "2클릭 플레어" }, { "crab", "크랩" } })
            add ((std::string ("pattern|") + en).c_str(), ko);
        for (auto [en, ko] : { std::pair { "off", "끔" }, { "bits", "비트" }, { "turns", "바퀴" }, { "smooth", "부드럽게" }, { "sharp", "날카롭게" } })
            add ((std::string ("value|") + en).c_str(), ko);
        add ("fx master", "마스터");
        add ("fx master on", "마스터 켜기");
        add ("rack off", "랙 꺼짐");
        // 0.6.1: the safety limiter (the master's row) and the header's volume meter
        add ("limiter|safe", "세이프");
        add ("limiter|vintage", "빈티지");
        add ("limiter|off", "끔");
        add ("limiter", "리미터");
        add ("<b>limiter</b> the last step before the volume, always working (the rack off too): <b>safe</b> catches only what would go over -0.3 dBFS, the rest stays as it is · <b>vintage</b> squeezes the loud parts and rounds them off: push the master's input for more · <b>off</b> does nothing · each output on its own: outputs added together in the DAW can still go over",
             "<b>리미터</b> 볼륨 바로 앞의 마지막 단계로, 랙을 꺼도 늘 일해요: <b>세이프</b> −0.3 dBFS를 넘을 것만 잡고 나머지는 그대로 · <b>빈티지</b> 큰 소리를 눌러 둥글게 다듬어요. 마스터의 입력을 올리면 더 세게 · <b>끔</b> 아무것도 안 해요 · 출력마다 따로 잡아요: DAW에서 여러 출력을 합치면 넘을 수 있어요");
        add ("double-click: 0 dB", "두 번 클릭: 0 dB");
        add ("<b>volume</b> what leaves flipper: the top bar is left, the bottom one right; a tick holds the loudest moment, the red mark "
             "from the right end is the limiter at work, the dot lights when the sound reached the top (click it to clear). <b>drag</b> "
             "the handle (shift: finer) \xc2\xb7 <b>double-click</b> 0 dB \xc2\xb7 <b>click</b> the number to type one",
             "<b>볼륨</b> flipper에서 나가는 소리: 위 막대가 왼쪽, 아래 막대가 오른쪽이에요. 눈금은 가장 큰 순간을 잠깐 붙들고, "
             "오른쪽 끝에서 자라는 빨간 표시는 리미터가 줄이는 만큼, 점은 소리가 맨 위에 닿으면 켜져요(누르면 꺼짐). 손잡이를 "
             "<b>끌기</b>(Shift: 세밀하게) \xc2\xb7 <b>두 번 클릭</b> 0 dB \xc2\xb7 숫자를 <b>클릭</b>해 직접 쓰기");
        add ("<b>master</b> the end of the chain: every slot goes through it. Its knob: how much of the rack you hear (0 %: the sound as it "
             "goes in). Its lamp: the whole rack on or off; the slots keep their own lamps (faint while it is off). The fx pads always work.",
             "<b>마스터</b> fx 줄의 마지막 칸이에요. 모든 칸이 여기를 지나요. 노브: 랙 소리를 얼마나 들을지 (0 %: 들어온 소리 그대로). 램프: 랙 전체를 켜고 꺼요. 칸마다 램프는 그대로 남고, 꺼져 있는 동안 흐리게 보여요. fx 패드는 늘 돼요.");
        add ("fx keys", "fx 건반");
        add ("<b>pads</b> one slice per pad<br><b>melody</b> one slice across the keyboard<br><b>scratch</b> each pad scratches its slice on "
             "the record, with the pattern picked in the record row (FX screen). Right-click a pad: its own pattern<br><b>fx keys</b> the notes "
             "from pad 1's play the 16 fx pads<br>keyswitches: the lowest notes (C-2 to D#-2) switch this from a DAW clip and play nothing",
             "<b>패드</b> 패드마다 슬라이스 하나<br><b>멜로디</b> 한 슬라이스를 건반으로<br><b>스크래치</b> 패드를 치면 그 슬라이스를 판에서 스크래치해요. 패턴은 판 줄(fx 화면)에서 골라요. 패드에 오른쪽 클릭: 그 패드만의 패턴<br><b>fx 건반</b> 패드 1의 음부터 16음이 fx 패드 16개를 쳐요<br>키스위치: 맨 아래 음들(C-2–D#-2)로 DAW 트랙에서 이것을 바꿔요. 소리는 안 나요");
        add ("keyswitches", "키스위치");
        add ("4 notes from this one switch play as: pads \xc2\xb7 melody \xc2\xb7 scratch \xc2\xb7 fx keys. They play nothing, so a DAW clip "
             "can switch it (C-2 by default; violet on the melody keyboard)",
             "이 음부터 네 음이 연주 방법을 바꿔요: 패드 · 멜로디 · 스크래치 · fx 건반. 소리는 안 나서 DAW 트랙의 음으로 바꿀 수 있어요 (처음엔 C-2, 멜로디 건반에 보라색으로)");
        add ("cue mode", "큐 모드");
        // 0.6.0: the two screens (샘플러 / fx) and the fx screen's deck
        add ("sampler", "샘플러");
        add ("mode|fx", "fx");
        add ("fx", "fx");
        add ("follow the song", "곡 따라 돌기");
        add ("turns from the cue with the DAW", "재생하면 큐부터 돌아요");
        add ("set cue", "큐 놓기");
        add ("<b>when the DAW stops</b> <b>slowly</b>: the record slows to a stop like a turntable switched off \xc2\xb7 <b>at once</b>: it stops there. \xe2\x96\xb6, \xe2\x96\xa0 and the hold use the settings' record start time and record stop time",
             "<b>DAW가 멈추면</b> <b>천천히</b>: 전원을 끈 턴테이블처럼 천천히 서요 · <b>바로</b>: 그 자리에서 서요. ▶ ■와 판 잡기는 설정의 판 시작 시간과 판 멈춤 시간을 따라요");
        add ("<b>set cue</b> where the needle is now becomes the cue: following the song, the record runs from here",
             "<b>큐 놓기</b> 지금 바늘 자리가 큐가 돼요. 곡 따라 돌 때 여기서부터 돌아요");
        add ("<b>back to cue</b> the needle goes back to the cue", "<b>큐로 돌아가기</b> 바늘이 큐로 돌아가요");
        add ("back to cue", "큐로 돌아가기");
        add ("<b>follow the song</b> while the DAW plays the record runs with the song from its cue (a slice put on it, or "
             "set cue). Grab the platter or move the fader as it passes: write it as automation (touch or latch) and edit it "
             "after. Let go: it goes back to the song. Off: play and stop alone",
             "<b>곡 따라 돌기</b> DAW가 재생하는 동안 판이 큐(올린 슬라이스나 큐 놓기)부터 곡에 맞춰 돌아요. 지나가는 동안 판을 잡거나 페이더를 움직이면 오토메이션(터치나 래치)으로 적고 나중에 고칠 수 있어요. 손을 떼면 다시 곡에 맞춰요. 끄면 재생과 멈춤으로만 돌아요");
        add ("grain pitch", "그레인 음높이");
        add ("grain direction", "그레인 방향");
        add ("rack|forward", "포워드");
        add ("rack|reverse", "리버스");
        add ("<b>grain pitch</b> grain echo: each grain up or down by semitones (+12: an octave up)<br>grain only",
             "<b>그레인 음높이</b> 그레인 에코: 그레인마다 반음 단위로 올리거나 내려요 (+12: 한 옥타브 위)<br>그레인 모드에서만");
        add ("<b>forward</b> grains as they were \xc2\xb7 <b>reverse</b> each grain backwards<br>grain only",
             "<b>포워드</b> 그레인을 그대로 · <b>리버스</b> 그레인마다 거꾸로<br>그레인 모드에서만");
        add ("with the song", "곡에 맞춰");
        add ("spin down when the DAW stops", "DAW가 멈추면 천천히 멈춤");
        add ("play as|fx", "fx");
        add ("scratch mode, while the DAW plays: the record runs with the song from its cue; grab it or move the fader and write it as automation",
             "스크래치 모드에서 DAW가 재생되는 동안 판이 큐부터 곡에 맞춰 돌아요. 판을 잡거나 페이더를 움직여 오토메이션으로 적어요");
        add ("<b>cue mode</b> (the name's list, or the settings) in scratch mode, while the DAW plays, the record runs with the song from the needle's cue (where you "
             "put it). Grab the platter or move the fader as it passes: write it as automation (touch or latch) and edit it after. "
             "Let go: it goes back to the song. The DAW stops: it spins down",
             "<b>큐 모드</b> (이름을 눌러 나오는 목록이나 설정에서) 스크래치 모드에서 DAW가 재생되는 동안, 판이 바늘을 놓은 자리(큐)부터 곡에 맞춰 돌아요. 지나가는 동안 판을 잡거나 페이더를 움직이면 오토메이션(터치나 래치)으로 적어 두고 나중에 고칠 수 있어요. 손을 떼면 다시 곡에 맞춰요. DAW가 멈추면 천천히 멈춰요");
        add ("when the DAW stops", "DAW가 멈추면");
        add ("faster in, played back lower: a grittier top, more sound fits", "빠르게 담아 낮춰 틀어요: 윗소리가 거칠어지고 더 길게 담겨요");
        add ("spin down", "천천히 멈춤");
        add ("stop at once", "바로 멈춤");
        add ("cue mode: how the record stops with the DAW (spin down: it slows like a turntable switched off)",
             "큐 모드: DAW가 멈출 때 판이 서는 방법 (천천히 멈춤: 전원을 끈 턴테이블처럼 느려지며 서요)");

        // the drum branch: the drum screen
        add ("mode|drum", "드럼");
        add ("cell %d", "셀 %d");
        add ("channel 10 drums", "채널 10 드럼");
        add ("channel 10 drums: while a drum cell holds a sample, C1 to D#2 on MIDI channel 10 play cells 1 to 16 (not the fx pads); other channels stay as they are",
             "채널 10 드럼: 드럼 셀에 샘플이 하나라도 있으면 MIDI 채널 10의 C1–D#2가 셀 1–16을 쳐요 (fx 패드는 안 쳐요). 다른 채널은 그대로예요");
        add ("sampler pad 1 from", "샘플러 패드 1");
        add ("drum cell 1 from", "드럼 셀 1");
        add ("fx pads from", "fx 패드");
        add ("scratch zone from", "스크래치 구역");
        add ("pads / melody switch", "패드 / 멜로디 전환");
        add ("pads / melody switch from", "패드 / 멜로디 전환 시작음");
        add ("where two zones share keys (a red mark), the first of these plays them: keyswitches, scratch, fx pads, drum cells "
             "(while one holds a sample), sampler",
             "두 구역이 같은 건반을 쓰면(빨간 표시) 이 순서로 먼저 것이 쳐요: 키스위치, 스크래치, fx 패드, 드럼 셀(샘플이 있을 때), 샘플러");
        add ("new flipper's keys", "새 flipper 건반");
        add ("sampler first", "샘플러 먼저");
        add ("drums first", "드럼 먼저");
        add ("sampler first: the sampler from C3, the drum cells from C6 \xc2\xb7 drums first: the other way round. Only for a new flipper; "
             "a saved project keeps its keys",
             "샘플러 먼저: 샘플러가 C3부터, 드럼 셀이 C6부터 \xc2\xb7 드럼 먼저: 그 반대. 새 flipper에만 적용되고, 저장된 프로젝트는 자기 건반 그대로예요");
        add ("MIDI notes (as set below; by default): C-2 pads \xc2\xb7 C#-2 melody \xc2\xb7 C-1 to D#0 scratch \xc2\xb7 C1 to D#2 fx pads \xc2\xb7 C3 and up "
             "the pads \xc2\xb7 C6 to D#7 the drum cells while one holds a sample (the pads go round them). The same on every screen",
             "MIDI 음 (아래에서 바꿀 수 있어요, 기본값): C-2 패드 \xc2\xb7 C#-2 멜로디 \xc2\xb7 C-1–D#0 스크래치 \xc2\xb7 C1–D#2 fx 패드 \xc2\xb7 C3부터 패드 "
             "\xc2\xb7 C6–D#7 드럼 셀(샘플이 있을 때, 패드는 그 자리를 건너뛰어요). 어느 화면에서나 같아요");
        add ("drum channel", "드럼 채널");
        add ("drum channel: C1 to D#2 on it play drum cells 1 to 16 on any screen (not the fx pads); other channels stay as they are",
             "드럼 채널: 이 채널의 C1–D#2가 어느 화면에서든 드럼 셀 1–16을 쳐요 (fx 패드는 안 쳐요). 다른 채널은 그대로예요");
        add ("drop a sample", "샘플을 끌어다 놓으세요");
        add ("output %d", "출력 %d");
        add ("choke group", "초크 그룹");
        add ("choke|none", "없음");
        add ("cell|clear", "비우기");
        add ("pan", "팬");
        add ("load\xe2\x80\xa6", "불러오기\xe2\x80\xa6");
        add ("a sample for cell %d", "셀 %d에 넣을 샘플");
        add ("save the kit\xe2\x80\xa6", "킷 저장\xe2\x80\xa6");
        add ("open a kit\xe2\x80\xa6", "킷 열기\xe2\x80\xa6");
        add ("save the kit", "킷 저장");
        add ("open a kit", "킷 열기");
        add ("new kit", "새 킷");
        add ("rack|warm", "온기");
        add ("rack|rack order", "랙 순서");
        add ("rack|after FX", "FX 뒤");
        add ("rack|tape dust", "테이프 먼지");
        add ("rack|vinyl crackle", "LP 잡음");
        add ("wow", "와우");
        add ("flutter", "플러터");
        add ("tape wow", "테이프 와우");
        add ("tape flutter", "테이프 플러터");
        add ("slow pitch drift", "음높이가 천천히 오르내려요");
        add ("fast pitch fluctuations", "음높이가 빠르고 미세하게 떨려요");
        add ("<b>wow</b> slow pitch drift from changes in tape speed", "<b>와우</b> 테이프 속도가 달라지면서 음높이가 천천히 오르내려요");
        add ("<b>flutter</b> fast, fine pitch fluctuations", "<b>플러터</b> 음높이가 빠르고 미세하게 떨려요");
        add ("drive mod", "입력 변화");
        add ("vary tape drive with the beat", "박자에 맞춰 테이프에 들어가는 신호의 세기가 변해요");
        add ("<b>drive mod</b> varies the tape drive in time with the beat.",
             "<b>입력 변화</b> 박자에 따라 테이프에 들어가는 신호의 세기가 달라져요");
        add ("rack|clean", "투명");  // (0.7.2, #29: not the clean engine's name)
        add ("rack|steps", "계단");
        add ("rack|smooth", "부드럽게");  // (0.7.2, #29: as the MIDI list's "계단 · 부드럽게")
        add ("color", "컬러");
        add ("tiny", "타이니");
        add ("light", "라이트");
        add ("galaxy", "갤럭시");
        add ("room", "룸");
        add ("grain", "그레인");
        add ("position", "위치");
        add ("size", "크기");
        add ("density", "밀도");
        add ("grain position", "그레인 위치");
        add ("grain size", "그레인 크기");
        add ("grain LFO rate", "그레인 LFO 속도");
        add ("grain LFO depth", "그레인 이동 폭");
        add ("LFO rate", "LFO 속도");
        add ("grain|depth", "깊이");
        add ("sweep position with a sine wave. 0.25 Hz takes four seconds per cycle.", "사인파로 위치를 움직여요. 0.25 Hz에서는 4초에 한 번 왕복해요.");
        add ("set how far position moves within each slice. zero turns the LFO off.", "각 슬라이스 안에서 움직일 거리를 정해요. 0에서는 LFO가 꺼져요.");
        add ("grain density", "그레인 밀도");
        add ("repitch links pitch and speed. stretch separates them. in grain, hold a slice and switch engines to change its tone.",
             "리피치는 음높이와 속도가 함께 바뀌고, 스트레치는 따로 조절해요. 그레인에서는 홀드로 조각을 길게 연주하며 엔진을 바꿔 음색을 비교해 보세요.");
        add ("move through each slice while holding a note. reverse reads from the other end.",
             "건반을 누른 채 슬라이스 안에서 소리를 고르세요. 역재생은 끝부터 읽어요.");
        add ("short grains sound rough. longer grains preserve more of the note.",
             "짧으면 입자가 도드라지고 길면 원래 음이 더 잘 들려요.");
        add ("turn up to overlap more grains for a smoother texture.",
             "올릴수록 더 많은 입자가 겹쳐 소리가 매끄러워져요.");
        add ("crackle", "크래클");
        add ("hiss", "히스");
        add ("dust", "더스트");
        add ("fold", "폴드");
        add ("clip", "클립");
        add ("tube", "튜브");
        add ("half", "절반 속도");
        add ("half speed", "절반 속도");  // (0.7.2, #44: the fx pad's whole name, in lists and the MIDI list)
        add ("select all", "모두 선택");
        add ("group %d", "그룹 %d");
        add ("echo send", "에코 센드");
        add ("space send", "스페이스 센드");
        add ("sends", "센드");
        add ("how much of this cell goes to the echo. There is one echo for all cells, to save CPU. The echo plays on the main output (output 1).",
             "이 셀 소리를 에코로 보내는 양이에요. 에코는 연산을 아끼려고 하나만 돌고, 모든 셀이 여기로 보내요. 에코는 메인(1번 출력)으로 나와요.");
        add ("how much of this cell goes to the space. There is one space for all cells, to save CPU. The space plays on the main output (output 1).",
             "이 셀 소리를 스페이스로 보내는 양이에요. 스페이스는 연산을 아끼려고 하나만 돌고, 모든 셀이 여기로 보내요. 스페이스는 메인(1번 출력)으로 나와요.");
        add ("kit sends", "킷 보내기");
        add ("all cells", "모든 셀");
        add ("%d cells", "셀 %d개");
        // 0.7.0: the outside review's usability points
        add ("a stereo balance: all the way to one side, the other side of a stereo sample is gone",
             "스테레오 밸런스예요: 한쪽 끝까지 돌리면 스테레오 샘플의 반대쪽 소리는 사라져요");
        add ("a cell hit again rings over itself (louder); cells in the same choke group cut each other off",
             "셀을 다시 치면 앞소리 위에 겹쳐 울려요(더 커져요). 같은 초크 그룹의 셀은 서로 끊어요");
        add ("samples", "샘플");
        add ("(off: on 1)", "(꺼짐: 1로)");
        add ("(multi-output insert only)", "(멀티 출력으로 넣었을 때만)");
        add ("inserted as multi-output", "멀티 출력으로 넣음");
        add ("outputs 2 to 16: connect that output in the DAW (to a mixer track, or as another track's input); a cell on an output the DAW has off plays on output 1",
             "출력 2–16: DAW에서 그 출력을 연결하세요(믹서 트랙이나 다른 트랙의 입력으로). DAW가 꺼 둔 출력에 둔 셀은 출력 1로 나와요");
        add ("outputs 2 to 16 need flipper inserted as a multi-output instrument in the DAW, and \"inserted as multi-output\" on "
             "(the settings, or a cell's output menu); off, every cell plays on output 1",
             "출력 2–16을 쓰려면 DAW에서 flipper를 멀티 출력 악기로 넣고, \"멀티 출력으로 넣음\"을 켜세요(설정이나 셀의 출력 메뉴). 끄면 모든 셀이 출력 1로 나와요");
        add ("drum cells on outputs 2 to 16 play there only when flipper is inserted as a multi-output instrument in the DAW and this is on; off, they play on output 1",
             "출력 2–16에 둔 드럼 셀은 DAW에서 flipper를 멀티 출력 악기로 넣고 이것을 켰을 때만 그 출력으로 나와요. 끄면 출력 1로 나와요");
        add ("%d cells: dragging moves them all by the same amount, a typed number sets them all to it",
             "셀 %d개: 끌면 모두 같은 만큼 움직이고, 숫자를 치면 모두 그 값이 돼요");
        add ("right-click a cell for more: its output, its choke group, saving the kit",
             "셀을 오른쪽 클릭하면 더 있어요: 출력, 초크 그룹, 킷 저장");
        add ("shown", "보는 중");
        add ("save this kit first?", "지금 킷을 먼저 저장할까요?");
        add ("my kit", "내 킷");
        add ("the kit is empty", "킷이 비어 있어요");
        add ("the kit could not be saved", "킷을 저장하지 못했어요");
        add ("the kit could not be opened", "킷을 열지 못했어요");
        add ("the pads changed while the kit was loading", "킷을 불러오는 동안 패드가 바뀌어서 현재 상태를 유지했어요");
        // (kits) a kit from elsewhere: what was left out
        add ("only 16 cells: left out", "셀이 16개라서 빠졌어요");
        add ("only 16 cells: the slices after 16 left out", "셀이 16개라서 16번째 뒤 슬라이스는 빠졌어요");
        add ("no samples in that folder", "그 폴더에 샘플이 없어요");
        add ("not found next to the kit", "킷 옆에서 찾지 못했어요");
        add ("layered: its loudest layer only", "여러 겹이라 가장 센 겹만 넣었어요");
        add ("none of the kit's samples were found", "킷의 샘플을 하나도 찾지 못했어요");
        add ("its tune rounded to whole semitones", "튠을 반음 단위로 맞췄어요");
        add ("reversed in the kit: put in reversed", "킷에서 거꾸로였던 소리라 뒤집어서 넣었어요");
        // (0.7.1, 레네) icon keys: what each does, after its name in its tip
        add ("back one step", "한 단계 전으로 돌아가요");
        add ("the step undone, again", "되돌린 것을 다시 해요");
        add ("every sound stops now", "모든 소리를 바로 멈춰요");
        add ("on: point at anything to read what it does", "켜면 무엇이든 가리켜서 설명을 볼 수 있어요");
        add ("audio, MIDI, looks and more", "오디오, MIDI, 모양 등을 바꿔요");
        add ("dark colours", "어두운 색으로 바꿔요");
        add ("light colours", "밝은 색으로 바꿔요");
        add ("pick an audio file to chop", "자를 오디오 파일을 골라요");
        add ("record an input or resample output 1 with FX", "입력을 녹음하거나 FX가 적용된 출력 1을 리샘플링해요");
        add ("resample output 1 with FX", "FX가 적용된 출력 1을 리샘플링해요");
        add ("markers you move snap to the hits", "옮기는 마커가 소리 시작점에 붙어요");
        add ("this slice plays backwards", "이 슬라이스를 거꾸로 재생해요");
        add ("this slice is left out; the pads after it move up", "이 슬라이스를 빼요. 뒤의 패드가 한 칸씩 당겨져요");
        add ("preview", "미리 듣기");
        add ("chops again the way the tab shown does", "보이는 탭의 방식으로 다시 잘라요");
        add ("the record spins; press again to stop", "판이 돌아가요. 한 번 더 누르면 멈춰요");
        add ("the record stops", "판이 멈춰요");
        add ("record|play", "재생");  // (the record row's ▶ in its tip)
        // (0.7.1, 레네) the bug report
        add ("report a bug", "버그 제보");
        add ("found a bug?", "버그를 찾았나요?");
        // (0.7.1, 레네) the channels heard and the stereo view
        add ("stereo view", "스테레오로 보기");
        add ("the left and right channels as two lanes", "왼쪽과 오른쪽을 두 줄로 봐요");
        add ("channels", "채널");
        add ("as it is", "원래 소리 그대로");
        add ("the left alone, in mono", "왼쪽만 모노로");
        add ("the right alone, in mono", "오른쪽만 모노로");
        add ("the middle (the same on both sides)", "미드만 (양쪽에 같은 소리)");
        add ("the side (left minus right: the vocal and the kick in the middle go)", "사이드만 (좌우 차이, 가운데 보컬·킥이 빠져요)");
        add ("it is a mono file.", "모노 파일이에요.");
        add ("stereo view: on", "스테레오로 보기: 켬");  // (0.7.2: the tooltip's words, not 뷰)
        add ("stereo view: off", "스테레오로 보기: 끔");
        // (0.7.2, 레네 approved) the channels by name in Korean (one word each)
        add ("channel|left", "왼쪽");
        add ("channel|right", "오른쪽");
        add ("channel|mid", "미드");  // (0.7.3, 레네: "미드 사이드가 가운데 양옆으로 된건 오역")
        add ("channel|side", "사이드");
        add ("pick which channels you hear", "들을 채널 고르기");
        add ("tell us what went wrong; you see everything that goes before it is sent", "무엇이 잘못됐는지 알려 주세요. 보내기 전에 보내는 내용을 모두 볼 수 있어요");
        add ("what happened", "무슨 일이 있었나요?");  // (0.7.2, #57: a question, as its neighbours)
        add ("what you did, and what went wrong", "무엇을 했고, 무엇이 잘못됐는지");
        add ("what you expected (optional)", "원래 어떻게 되길 바랐나요? (선택)");
        add ("for example: pad 4 should have played to the end", "예를 들면: 패드 4가 끝까지 재생되길 바랐어요");  // (0.7.2, #57: an example, not a 4th "optional")
        add ("optional", "선택");
        add ("does it happen again if you do the same thing?", "다시 해도 똑같은 현상이 생기나요?");  // (레네: the form's words)
        add ("yes", "네");
        add ("no", "아니요");  // (0.7.2, #30: the word on the screen; the form still gets its own 아니오, BugReport.cpp)
        add ("sometimes", "가끔");
        add ("email (optional)", "이메일 (선택)");
        add ("your email, to hear back (optional)", "답장 받을 이메일 (선택)");
        add ("your email is only used to reply to you", "이메일을 적으면 답장할 때만 써요");
        add ("technical info (all of what goes)", "기술 정보 (보내는 내용 전부, 개발자가 읽도록 영어로)");  // (0.7.2, #57)
        add ("include it", "함께 보내기");
        add ("I agree to send the above anonymously, used only to fix bugs", "위 내용을 익명으로 보내고, 버그 수정에만 쓰는 데 동의해요");
        add ("send", "보내기");
        add ("save as a file", "파일로 저장");
        add ("window|close", "닫기");
        add ("sending...", "보내는 중...");
        add ("sent, thank you", "보냈어요. 고마워요");
        add ("could not send it here", "여기서 보내지 못했어요");
        add ("It is copied: paste it into the page that opened, or save it as a file.", "내용을 복사해 뒀어요. 열린 페이지에 붙여 넣거나 파일로 저장해 주세요.");
        add ("It is copied: save it as a file to send it later.", "내용을 복사해 뒀어요. 파일로 저장해 두었다가 나중에 보내 주세요.");
        add ("saved", "저장했어요");
        add ("the file could not be saved", "파일을 저장하지 못했어요");
        add ("the report form is not set up yet", "제보 양식이 아직 준비되지 않았어요");
        add ("the report could not reach the form", "제보 양식에 닿지 못했어요");
        add ("the form asked to sign in", "양식이 로그인을 요구했어요");
        add ("the form did not take the report", "양식이 제보를 받지 않았어요");
        add ("tick the box above to send: you agree to send it anonymously, only to fix bugs.", "보내려면 위 칸에 동의해 주세요: 익명으로 보내고 버그 수정에만 써요.");
        add ("write what happened first.", "무슨 일이 있었는지 먼저 적어 주세요.");
        add ("flipper closed unexpectedly last time. Report it?", "지난번에 flipper가 갑자기 꺼졌어요. 제보할까요?");
        add ("report it", "제보하기");
        add ("no thanks", "괜찮아요");
        add ("don't ask again", "다시 묻지 않기");
        add ("sent a moment ago: wait a little before sending again.", "방금 보냈어요. 조금 기다렸다가 다시 보내 주세요.");
        add ("pads with built-in sounds or plugins (no sample) left out", "샘플이 없는 내장 사운드나 플러그인 패드는 빠졌어요");
        add ("no samples in that kit", "그 킷에 샘플이 없어요");
        add ("no kits in it", "킷이 없어요");
        add ("not a drum kit", "드럼 킷이 아니에요");
        add ("high-quality time stretch", "고품질 타임 스트레치");
        add ("hold to hear the whole file", "누르는 동안 파일 전체를 들어요");
        add ("DAW tempo is on: the DAW's tempo sets the speed. Turn DAW tempo off to set it here.", "DAW 템포가 켜져 있어서 DAW 템포가 속도를 정해요. 여기서 정하려면 DAW 템포를 꺼요.");
        add ("one slice at least stays: every slice picked can't be skipped.", "슬라이스가 하나는 남아야 해서, 모두 고른 채로는 스킵할 수 없어요.");
        add ("load a sample first.", "먼저 샘플을 불러와 주세요.");  // (0.7.2, #30: what to do: -해 주세요)
        add ("stop the lazy chop first.", "먼저 레이지 찹을 멈춰 주세요.");
        add ("chop the sample into slices first.", "먼저 샘플을 슬라이스로 잘라 주세요.");
        add ("set a start or an end first: it keeps only start to end.", "먼저 시작이나 끝을 옮겨요. 시작부터 끝까지만 남겨요.");
        add ("a one-shot has no tempo to follow the DAW's. Set the sample to loop to turn this on.", "원샷은 템포가 없어서 DAW 템포를 따라가지 않아요. 샘플을 루프로 바꾸면 켤 수 있어요.");
        add ("the sample has no tempo yet. Type its BPM to turn this on.", "샘플의 템포를 아직 몰라요. BPM을 적으면 켤 수 있어요.");
        add ("the DAW tells no tempo (it may be stopped).", "DAW가 템포를 알려 주지 않아요 (멈춰 있을 수 있어요).");
        add ("on: the best sound (a pad may take a moment) \xc2\xb7 off: lighter and faster",
             "켬: 가장 좋은 소리 (패드 하나가 잠깐 걸릴 수 있어요) \xc2\xb7 끔: 더 가볍고 빨라요");  // (0.7.2, #31: the libraries' names are in the credits)
        add ("WAV kit for Logic · FL · Ableton…", "로직 · FL · 에이블톤용 WAV 킷…");
        add ("as heard", "들리는 그대로");
        add ("as heard, with the echo and space", "들리는 그대로, 에코와 스페이스까지");
        add ("the samples as they are", "샘플 그대로");
        add ("a folder for the WAV kit", "WAV 킷을 둘 폴더");
        add ("the WAV kit is in %s", "WAV 킷을 %s에 만들었어요");
        add ("the kit is too long for one file of 16 slices", "킷이 너무 길어서 16슬라이스 파일 하나로 만들 수 없어요");
        add ("the drum zone (C6 to D#7 unless the settings move it) plays the cells on any screen \xc2\xb7 MIDI channel 10: C1 to D#2 too \xc2\xb7 drop files on a cell \xc2\xb7 outputs 2 to 16: turn them on in the DAW "
             "(a multi-output instrument); a cell on an output that is off plays on output 1 \xc2\xb7 output 1 goes through the fx rack and carries the echo and "
             "space sends, the others do not",
             "드럼 구역(설정에서 옮기지 않으면 C6–D#7)이 어느 화면에서든 셀을 쳐요 \xc2\xb7 MIDI 채널 10에서는 C1–D#2도 \xc2\xb7 셀에 파일을 끌어다 놓으세요 \xc2\xb7 출력 2–16은 DAW에서 켜요(멀티 출력 악기). "
             "꺼진 출력의 셀은 출력 1로 나와요 \xc2\xb7 출력 1만 FX 랙을 거치고, 에코 · 스페이스 센드도 출력 1로 나와요");

        // 0.6.3: the touch strips, the cut key, the gesture's drawer, echo in ms, the fader's direction, the volume's number,
        // the credits, the update notice
        add ("strip|repeat", "반복");
        add ("strip|filter", "필터");
        add ("more", "더 보기");
        add ("close", "접기");
        add ("cut", "컷");
        add ("back", "뒤로");
        add ("all 8 scratch patterns", "스크래치 패턴 (8종)");
        add ("MIDI scratch keys", "MIDI 건반 스크래치");
        add ("follow default (%s)", "기본 패턴 (%s)");
        add ("close scratch setup and return to FX controls (Esc)", "스크래치 설정을 닫고 FX 화면으로 돌아가요 (Esc)");
        add ("open all 8 scratch patterns, speed, per-slice overrides & MIDI scratch keys", "8가지 스크래치 패턴, 속도, 슬라이스별 지정 및 MIDI 건반 스크래치 설정 열기");
        add ("hold to scratch the active slice on beat \xc2\xb7 tap a pad to pick which slice gets scratched", "누르는 동안 현재 슬라이스를 박자에 맞춰 스크래치해요 \xc2\xb7 패드를 쳐서 대상 슬라이스 변경");
        add ("bind a MIDI knob/button to switch scratch patterns", "MIDI 컨트롤러로 스크래치 패턴을 바꿀 수 있게 연결");
        add ("give this slice its own dedicated scratch style, or follow the main pattern", "이 슬라이스에만 별도 스크래치 패턴을 지정하거나 기본 패턴을 따라가요");
        add ("play scratches live on 16 MIDI keyboard notes (one key per slice)", "MIDI 건반 16개로 슬라이스별 스크래치를 실시간 연주해요");
        add ("xy fx active", "XY FX 켜기");
        add ("xy fx program", "XY FX 프로그램");
        add ("xy fx x", "XY FX 가로 (X)");
        add ("xy fx y", "XY FX 세로 (Y)");
        add ("echo chip", "에코 칩");
        add ("melody uses these keys (Settings \xe2\x86\x92 MIDI)", "멜로디가 이 건반 사용 중 (설정 \xe2\x86\x92 MIDI)");
        add ("MIDI learn XY FX", "XY FX MIDI 연결");
        add ("every pattern", "모든 패턴");
        add ("the pattern above", "위 패턴 그대로");  // (0.7.2, #70)
        add ("slice %d's pattern", "슬라이스 %d의 패턴");
        add ("selected slice's pattern", "고른 슬라이스의 패턴");
        add ("follow scratch pattern (%s)", "기본 스크래치 패턴 (%s)");
        add ("gesture|forward", "포워드");
        add ("gesture|tear", "티어");
        add ("gesture|2-click", "2클릭");
        add ("gesture|crab", "크랩");
        add ("rack|sync", "싱크");
        add ("rack|ms", "ms");
        add ("repeat strip", "반복 스트립");
        add ("repeat step", "반복 길이");
        add ("triplets", "셋잇단");
        add ("filter strip", "필터 스트립");
        add ("filter strip place", "필터 스트립 자리");
        add ("echo sync \xc2\xb7 ms", "에코 싱크 \xc2\xb7 ms");
        add ("echo ms", "에코 ms");
        add ("<b>repeat</b> hold it: the sound repeats at the step under your finger, 1 bar at the left to 1/64 at the right. "
             "Slide while you hold it to change the step at once; let go and it plays on. The notes C1 \xc2\xb7 C#1 \xc2\xb7 D1 \xc2\xb7 D#1 \xc2\xb7 E1 "
             "(1/2, 1/4, 1/8, 1/16, 1/32) hold it too. A host can automate it; right-click: MIDI learn",
             "<b>반복</b> 누르고 있으면 손가락 아래 길이로 소리가 되풀이돼요. 왼쪽 끝 1마디부터 오른쪽 끝 1/64까지. "
             "누른 채 밀면 길이가 바로 바뀌고, 떼면 원래대로 이어져요. C1 \xc2\xb7 C#1 \xc2\xb7 D1 \xc2\xb7 D#1 \xc2\xb7 E1 "
             "(1/2, 1/4, 1/8, 1/16, 1/32) 음으로도 눌러요. DAW 오토메이션 가능, 오른쪽 클릭: MIDI 지정");
        add ("<b>filter</b> hold it: the middle is open, to the left a low-pass closes, to the right a high-pass. Let go and it "
             "opens again. F#1 and G1 hold it half way. A host can automate it; right-click: MIDI learn",
             "<b>필터</b> 누르고 있으면: 가운데는 열림, 왼쪽으로 갈수록 로우패스가 닫히고 오른쪽으로 갈수록 하이패스가 닫혀요. "
             "떼면 다시 열려요. F#1과 G1은 반쯤 눌러요. DAW 오토메이션 가능, 오른쪽 클릭: MIDI 지정");
        add ("<b>triplets</b> the repeat strip's steps in threes (1/8T: three in a quarter note)",
             "<b>셋잇단</b> 반복 스트립의 길이를 셋잇단으로 (1/8T: 4분음표 하나에 셋)");
        add ("<b>cut</b> the fader shut while you hold it (D2 by default)", "<b>컷</b> 누르는 동안 페이더를 닫아요 (기본값 D2)");
        add ("<b>more</b> every scratch pattern, how long one goes, the selected slice's own pattern and MIDI learn",
             "<b>더 보기</b> 모든 스크래치 패턴, 한 번의 길이, 고른 슬라이스만의 패턴, MIDI 지정");
        add ("<b>this slice's own</b> the selected slice can scratch with a pattern of its own; \xe2\x80\xb9 \xe2\x80\xba pick it",
             "<b>이 슬라이스만</b> 고른 슬라이스는 자기만의 패턴으로 긁을 수 있어요. ‹ › 로 골라요");
        add ("<b>scratch pattern</b> sets what <b>scratch!</b> and the scratch zone keys do with the selected slice, over and over while held. More: every pattern, length and per-slice pattern",
             "<b>스크래치 패턴</b> <b>스크래치!</b> 버튼과 스크래치 구역 건반이 고른 슬라이스를 긁는 방법이에요. 더 보기: 모든 패턴, 길이, 슬라이스별 패턴");
        add ("<b>sync</b> the time on the DAW's beat \xc2\xb7 <b>ms</b> the time in milliseconds, whatever the tempo",
             "<b>싱크</b> DAW 박자에 맞춘 시간 \xc2\xb7 <b>ms</b> 템포와 상관없이 밀리초로");
        add ("<b>time</b> in milliseconds (1 to 2000)<br>shortest: digital, grain and chip 20 ms, tape about 75 ms (shorter plays twice as long)",
             "<b>시간</b> 밀리초 (1–2000)<br>가장 짧은 시간: 디지털·그레인·칩은 20 ms, 테이프는 약 75 ms예요 (더 짧으면 두 배로 울려요)");
        add ("the whole sample's loudest point from S to E up to 0 dB", "S부터 E까지 가장 큰 소리를 0 dB로 (샘플 전체에)");
        add ("updates", "업데이트");
        add ("update notice", "업데이트 알림");
        add ("once a day flipper checks whether a newer version is out and shows a small dot by its name; it sends nothing of yours (only the request itself)",
             "하루 한 번 새 버전이 나왔는지 보고, 있으면 이름 옆에 작은 점을 켜요. 확인 요청 말고는 아무 정보도 보내지 않아요");
        add ("get it", "받으러 가기");
        add ("stop telling me about this version", "이 버전은 그만 알리기");
        add ("a new version %s is out", "새 %s 버전이 나왔어요");  // (0.7.0 review: "0.7.2이" wants 가; 버전이 is right after any number)
        add ("made by %s", "made by %s");  // (0.7.2, #43: an English brand line on the about card, as "© tripper" beside it)
        add ("m4a and caf files open on the Mac only: save it as wav or flac", "m4a와 caf 파일은 맥에서만 열려요: wav나 flac으로 저장해서 넣어 주세요");
        add ("flipper is free software with no warranty: its source under the MIT License, this plug-in under the AGPL-3.0 (it uses JUCE and Rubber Band). "
             "Built with JUCE, Rubber Band, Signalsmith Stretch, libFLAC, Ogg Vorbis, Opus and fonts under the OFL: the licences are beside the plug-in (THIRD_PARTY_NOTICES.txt)",
             "flipper는 보증 없는 자유 소프트웨어예요: 소스는 MIT 라이선스, 이 플러그인은 JUCE와 Rubber Band를 써서 AGPL-3.0이에요. "
             "JUCE, Rubber Band, Signalsmith Stretch, libFLAC, Ogg Vorbis, Opus와 OFL 글꼴로 만들었고, 라이선스는 플러그인 옆에 있어요(THIRD_PARTY_NOTICES.txt)");

        // 0.6.2: the fx deck of the deck page (round 2): its side column, the needle's setting, the times moved to the settings
        add ("the DAW plays it from the cue", "DAW가 재생하면 큐부터 돌아요");
        add ("scratch pattern", "스크래치 패턴");
        add ("deck|fx pads", "fx 패드");
        add ("deck|start timing", "시작 시점");
        add ("deck|now", "바로");
        add ("slowly", "천천히");
        // (레네, after 0.7.2) the deck's state on the record's strip
        add ("<b>when the DAW plays</b> <b>slowly</b>: the record comes up to speed like a turntable switched on (under half a second), then it is in time with the song \xc2\xb7 <b>at once</b>: it starts on the beat",
             "<b>DAW가 재생하면</b> <b>천천히</b>: 전원을 켠 턴테이블처럼 반 초 안에 제 속도로 올라온 뒤 곡에 맞춰요 · <b>바로</b>: 박에 맞춰 바로 돌아요");
        add ("<b>scratch!</b> hold to scratch the selected slice with the picked pattern (starts on the DAW's next 16th). Right-click: MIDI learn",
             "<b>스크래치!</b> 누르고 있는 동안 고른 슬라이스를 선택한 패턴으로 긁어요 (DAW의 다음 16분음표에 시작해요). 오른쪽 클릭: MIDI 지정");
        add ("<b>play it on the keyboard</b> 16 keys in a row scratch slices 1 to 16 with the pattern picked (or a slice's own pattern), over and over while held, harder hits pushing further. On a computer, the DAW's on-screen keyboard plays it too. <b>on | off</b>: the keyboard plays scratches or not. MIDI can learn it",
             "<b>건반으로 연주</b> 이어진 16건반이 슬라이스 1–16을 고른 패턴(슬라이스만의 패턴이 있으면 그것)으로 누르는 동안 되풀이해 긁어요. 세게 칠수록 멀리 밀고, 컴퓨터에선 DAW 화면 건반으로도 칠 수 있어요. <b>켬 | 끔</b>: 건반이 스크래치를 칠지. MIDI 지정이 돼요");
        add ("<b>from</b> the first of the 16 keys: \xe2\x80\xb9 \xe2\x80\xba a key (shift: an octave), drag or the wheel, a click types \"C-1\" or \"24\". It never goes over the other keys' places (the keyswitches, the fx pads, the drum cells, the pads)",
             "<b>시작</b> 16건반의 첫 건반이에요. ‹ ›로 한 건반씩 (Shift: 한 옥타브), 끌거나 휠로, 누르면 C-1이나 24처럼 쳐 넣어요. 다른 건반 자리(키스위치, fx 패드, 드럼 셀, 패드)와는 겹치지 않아요");
        add ("when the DAW plays", "DAW가 재생하면");
        add ("deck|DAW starts", "DAW가 재생하면");
        add ("deck|slow", "천천히");
        add ("deck|DAW stops", "DAW가 멈추면");
        add ("hear", "듣기");
        add ("hold it: the slice on the platter scratches with the pattern picked", "누르는 동안 판에 올린 슬라이스를 고른 패턴으로 긁어요");
        add ("play it on the keyboard", "건반으로 연주");
        add ("from", "시작");
        add ("the keyboard plays no scratches", "건반 스크래치 꺼짐");
        add ("keys %a\xe2\x80\x93%b = slices 1\xe2\x80\x93" "16", "건반 %a\xe2\x80\x93%b = 슬라이스 1\xe2\x80\x93" "16");
        add ("taken by the %s", "%s 자리예요");
        add ("drum cells", "드럼 셀");
        add ("deck|stopped", "멈춤");
        add ("deck|playing", "재생 중");
        add ("deck|with the song", "DAW에 맞춰 도는 중");
        add ("spinning on its own", "▶로 도는 중");
        add ("scratching by hand", "손으로 긁는 중");
        add ("pattern: %s", "패턴: %s");
        add ("held", "판 잡는 중");
        add ("slowing down", "멈추는 중");
        add ("spinning up", "올라오는 중");
        add ("off the song for now", "곡에서 잠깐 풀림");
        add ("gesture|baby", "베이비");
        add ("gesture|chirp", "처프");
        add ("gesture|trans", "트랜스");
        add ("gesture|flare", "플레어");
        add ("needle", "바늘");
        add ("on the cue", "큐 자리");
        add ("needle|fixed", "고정");
        add ("the tonearm sits on the groove where the slice on the platter starts (fixed: 35 % into the grooves); it moves only when "
             "that slice changes, never with the sound",
             "바늘은 판에 올린 슬라이스가 시작하는 홈에 앉아요 (고정: 홈의 35 % 자리). 그 슬라이스가 바뀔 때만 움직이고 소리를 따라가지 않아요");
        add ("the record's start and stop times (the hold and the DAW's start and stop use them too) and the scratch pattern's length",
             "판이 도는 데 걸리는 시간과 서는 데 걸리는 시간 (판 잡기와 DAW 재생 · 멈춤도 같은 시간), 스크래치 패턴 한 번의 길이");
        add ("<b>scratch pattern</b> what the scratch zone's notes (C-1 to D#0) do with their slice, over and over while held. Right-click: the pattern of the slice on the platter alone, and the other patterns",
             "<b>스크래치 패턴</b> 스크래치 구역 음(C-1–D#0)이 누르는 동안 그 슬라이스를 긁는 방법이에요. 오른쪽 클릭: 판에 올린 슬라이스만의 패턴, 그 밖의 패턴");
        add ("<b>chirp</b> · <b>baby</b> while held, the record scratches the slice on the platter with that pattern",
             "<b>처프</b> · <b>베이비</b> 누르는 동안 판에 올린 슬라이스를 그 패턴으로 긁어요");
        add ("slice %d's own", "슬라이스 %d만의 것");

        // 0.6.1: ▶ plays and stops, the hold (판 잡기), the cue's keys and their answers, MIDI's fixed zones, the screen
        add ("record hold", "판 잡기");
        add ("hold while pressed", "누르는 동안 판 잡기");
        add ("screen", "화면");
        add ("cue set", "큐 놓았어요");
        add ("back to the cue", "큐로 돌아갔어요");
        add ("with the DAW, from the cue", "DAW와 같이 큐부터 돌아요");
        add ("<b>play</b> the record turns from the needle, in the sound's mode and engine (keep tempo: on the DAW's tempo), "
             "the DAW stopped or not. Press again to stop",
             "<b>재생</b> 바늘 자리부터 판을 돌려요. DAW가 멈춰 있어도 돌아요. 지금 소리 모드와 엔진 그대로 (템포 유지면 DAW 템포에 맞아요). 한 번 더 누르면 멈춰요");
        add ("<b>hold</b> while you hold it, the record and the pads slow to a stop like a hand on the record; let go and they spin back up (following the song: back on the song). How fast: the settings' record stop time and record start time. A host can automate it (record hold), MIDI can learn it",
             "<b>판 잡기</b> 누르고 있는 동안 판과 패드 소리가 손으로 잡은 것처럼 느려지다 서요. 놓으면 다시 돌아요 (곡 따라 돌기 중이면 곡 자리로 돌아와요). 얼마나 빨리: 설정의 판 멈춤 시간과 판 시작 시간. DAW 오토메이션과 MIDI 지정이 돼요");
        add ("<b>follow the song</b> on: when the DAW plays, the record plays with it from its cue and keeps in time with the song. A hand, a pattern or the hold takes it off the song for a moment; back at full speed it is in time again. When the DAW stops, it stops too (when the DAW stops). Off: only \xe2\x96\xb6 and \xe2\x96\xa0 turn it",
             "<b>곡 따라 돌기</b> 켜면 DAW를 재생할 때 판도 큐부터 같이 돌고, 곡 박자에 맞춰 따라가요. 손, 패턴, 판 잡기가 잠깐 곡에서 떼어 놓아도, 다시 제 속도가 되면 곡 자리로 돌아와요. DAW가 멈추면 판도 멈춰요 (DAW가 멈추면). 끄면 ▶ ■로만 돌아요");
        add ("<b>set cue</b> the needle's place now becomes the cue, where the record starts: following the song, every DAW start plays the record from here, in time with the bar you set it on. Picking a slice under the waveform sets the cue too",
             "<b>큐 놓기</b> 지금 바늘 자리를 큐, 판이 시작하는 자리로 정해요. 곡 따라 돌 때는 DAW를 재생할 때마다 판이 여기서부터, 큐를 놓은 마디에 맞춰 돌아요. 파형 아래에서 슬라이스를 골라도 큐가 정해져요");
        add ("<b>back to cue</b> the needle jumps back to the cue at once (the cue stays where it is). Following the song while the DAW plays, it runs on from there",
             "<b>큐로 돌아가기</b> 바늘이 바로 큐로 돌아가요 (큐는 그대로예요). 곡 따라 도는 중이면 거기서부터 이어 돌아요");
        add ("scratch zone", "스크래치 구역");
        add ("scratch keys in melody", "멜로디일 때 스크래치 구역");
        add ("channel 16 in melody", "멜로디에서 채널 16만");
        add ("use FX channel", "지정 채널 유지");
        add ("In Pads, FX keys use the FX channel. In Melody, choose channel 16 only or keep the FX channel. Off disables FX keys in both modes. Mouse and MIDI learn still work.",
             "패드 연주에서는 지정한 FX 채널을 써요. 멜로디에서는 채널 16만 쓰거나 지정 채널을 유지할 수 있어요. 끔을 고르면 두 모드 모두 FX 건반이 꺼져요. 마우스와 MIDI 지정은 계속 쓸 수 있어요.");
        add ("keep", "유지");
        add ("give to melody", "멜로디에 양보");
        add ("MIDI notes: C-2 pads \xc2\xb7 C#-2 melody \xc2\xb7 C-1 to D#0 scratch \xc2\xb7 C1 to D#2 fx pads \xc2\xb7 C3 and up "
             "the pads. The same on both screens",
             "MIDI 음: C-2 패드 · C#-2 멜로디 · C-1–D#0 스크래치 · C1–D#2 fx 패드 · C3부터 패드. 두 화면에서 같아요");
        add ("%a to %b: a note scratches its slice with the picked pattern while held",
             "%a–%b: 누르는 동안 해당 슬라이스를 고른 패턴으로 긁어요");
        add ("give to melody: every note plays melody; the fx pads then listen on channel 16",
             "멜로디에 양보: 모든 음이 멜로디를 쳐요. fx 패드는 그때 16번 채널로만 들어요");
        add ("<b>pads</b> one slice per pad from C3. Extended Chop starts at C-2 and uses all 128 notes.<br><b>melody</b> play one slice across the keyboard. With the default FX keys setting, channel 16 plays FX in melody mode.",
             "<b>패드</b> C3부터 패드마다 슬라이스 하나씩 연주해요. 확장 찹은 C-2부터 128개 노트를 모두 써요.<br><b>멜로디</b> 슬라이스 하나를 건반 전체로 연주해요. 기본 설정에서는 멜로디 모드의 16번 채널로 FX를 연주해요.");
        // 0.6.1: the sampler screen as the approved draft (one top row, its short words), the engine chip, the fx screen's
        // short pad names and the record's tooltips
        add ("drums", "드럼");
        add ("engine: the machine the sound plays through. Click to pick one and its own settings",
             "엔진: 소리가 지나가는 기계예요. 눌러서 고르고 그 기계의 설정도 바꿔요");
        add ("engine: click to pick another machine and its settings", "엔진: 눌러서 다른 기계와 그 설정을 골라요");
        add ("drag the waveform to scratch", "파형을 끌면 스크래치해요");
        add ("fx pad short|cut", "컷");
        add ("gain", "게인");
        add ("normalize", "노멀라이즈");
        add ("<b>whole sample gain</b> the whole sample louder or softer (every pad, scratch and ▶ preview), before the effects; "
             "each slice's volume is in the row under. The sampler's only: the drum cells have their own. Drag up or down, double-click: 0 dB",
             "<b>전체 샘플 게인</b> 샘플 전체 소리를 키우거나 줄여요 (모든 패드, 스크래치, ▶ 미리 듣기까지). FX 앞이에요. 슬라이스마다의 볼륨은 아래 줄에 있어요. 샘플러에만 걸리고, 드럼 셀은 셀마다 따로 있어요. 위아래로 끌고, 더블클릭: 0 dB");
        add ("whole sample gain", "전체 샘플 게인");
        add ("drag up or down, double-click for 0 dB; ▶ plays the sample at it", "위아래로 끌고, 더블클릭: 0 dB. ▶도 이 게인으로 들려줘요");
        add ("<b>normalize</b> sets the gain so the loudest point between S and E reaches 0 dBFS. The sampler's only: a drum cell has its own",
             "<b>노멀라이즈</b> S와 E 사이에서 가장 큰 곳이 0 dBFS에 닿도록 게인을 맞춰요. 샘플러에만 걸리고, 드럼 셀은 셀마다 따로 있어요");
        add ("truncate", "잘라내기");
        add ("<b>truncate</b> keeps only S to E: the rest of the sample is cut away (the project and the flip save less). Undo brings it back",
             "<b>잘라내기</b> S부터 E까지만 남기고 나머지 샘플을 잘라내요 (프로젝트와 플립이 작아져요). 되돌리기로 돌아갈 수 있어요");
        add ("pad notes", "패드 음");
        add ("every key", "모든 건반");
        add ("white keys only", "흰 건반만");
        add ("white keys only: pad 1 is C3, pad 2 D3, pad 3 E3 \xe2\x80\xa6 (the black keys play nothing)",
             "흰 건반만: 패드 1 = C3, 패드 2 = D3, 패드 3 = E3 … (검은 건반은 소리 없음)");
        add ("keeps only S to E", "S–E만 남기기");
        add ("keeps only start to end", "시작–끝만 남기기");
        add ("the loudest point from start to end up to 0 dB", "시작–끝에서 가장 큰 소리를 0 dB까지");
        return m;
    }();
    return t;
}
} // namespace

bool korean() { return flag(); }
void setKorean (bool k) { flag() = k; }

namespace
{
std::mutex missMutex;
juce::StringArray& missed()
{
    static juce::StringArray m;
    return m;
}
} // namespace

void clearMisses()
{
    std::lock_guard lk (missMutex);
    missed().clear();
}

juce::StringArray misses()
{
    std::lock_guard lk (missMutex);
    return missed();
}

std::vector<std::pair<juce::String, juce::String>> entriesForTests()
{
    std::vector<std::pair<juce::String, juce::String>> all;
    for (auto& [en, ko] : table())
        all.emplace_back (en, ko);
    return all;
}

juce::String tr (const juce::String& english)
{
    if (! korean())
        return english;
    const auto& t = table();
    const auto it = t.find (english);
    if (it != t.end())
        return it->second;
    if (english.isNotEmpty())
    {
        std::lock_guard lk (missMutex);
        missed().addIfNotAlreadyThere (english);
    }
    return english;
}

juce::String tr (const juce::String& english, const char* context)
{
    if (! korean())
        return english;
    const auto& t = table();
    if (const auto it = t.find (juce::String (context) + "|" + english); it != t.end())
        return it->second;
    return tr (english);
}

juce::String koreanOf (const juce::String& english, const char* context)
{
    const auto& t = table();
    if (context != nullptr)
        if (const auto it = t.find (juce::String (context) + "|" + english); it != t.end())
            return it->second;
    if (const auto it = t.find (english); it != t.end())
        return it->second;
    return english;
}

juce::String iconTip (const juce::String& name, const juce::String& does) { return tr (name) + ": " + tr (does); }

juce::StringArray repeatedKeysForTests()
{
    table();
    return repeatedKeys();
}
} // namespace i18n
