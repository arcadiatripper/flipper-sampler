# Airwindows (MIT)

Airwindows by Chris Johnson, MIT License (`LICENSE`). The files here come from Airwindows Consolidated
(https://github.com/baconpaul/airwin2rack, commit 8a67b80e04230a5cf40e84d6e8b9a2fd70b13a75), which gathers the
Airwindows plugins into one C++ library without the old VST2 frame; its own code is MIT too (`LICENSE-consolidated.md`,
Copyright 2019-2026 Paul Walker).

Only the MIT parts were taken: the consolidated `src/` (each plugin's three files and the small base class). Nothing
from its `src-juce` or `src-rack` folders (those builds bring in GPL3 code) and nothing else from that repository.

The sixteen plugins flipper's effect rack uses (engine/src/Airwindows.cpp builds them):

| slot | plugin |
|---|---|
| distort | PurestSaturation (soft), Density3 (tube), ClipOnly3 (clip), Fracture2 (fold) |
| crush | DeRez5 |
| tape | ToTape9 |
| chorus | ChorusEnsemble |
| noise | TapeDust (dust) |
| echo | TapeDelay2 (tape) |
| space | kWoodRoom, kRockstar2, Galactic3, Ultralight2, VerbTiny |
| all | ADClip9 (input), SweetWide (width) |

The files are unchanged but for one thing (flipper 0.7.4): the `long double` in PurestSaturation and the long double
literals of the output dither in eleven of them (`5.5e-36l`, `1.1e-44l`, `3.553e-44l`, which made each sample's dither
an x87 sum) are plain `double`. On Apple silicon a long double is a double, so nothing changes there; on x86_64 the
sum below the float's last bit leaves the same samples (flipper's soundprint: 154 renders, both architectures, to the
bit), and under Rosetta, which emulates x87 slowly, the rack with every slot on took 45 % of a core (now 4 %).

flipper compiles them against a base of its own (engine/src/AirwindowsBase.h, the same
interface as `src/airwin_consolidated_base.h`, which is kept here for reference and not compiled) so that each plugin
draws its random numbers (the dither seed its constructor picks, TapeDust's dust) from a generator of its own with a
fixed seed: a bounce sounds the same every time, and the audio thread never calls the C library's `rand()`.
