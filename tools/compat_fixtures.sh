#!/bin/zsh
# flipper — (c) tripper by RENÉ
# SPDX-License-Identifier: MIT
#
# Makes tests/fixtures/compat/ again from the old versions' own processors (tools/compat_gen.cpp, see its head).
#   tools/compat_fixtures.sh <folder with one built worktree per version> <out folder>
# Each worktree is <folder>/<version>/ with build/flipper_compatgen_artefacts/Release/flipper_compatgen built in it:
#   v026 0d3707b   v030 084338e   v041 a3bec7a   v051 76e8b87   v061 ddfd5cb   v063 d360dbc   v064 939fde2
#   v0691drum f982175 (the drum branch, 0.6.91, built with COMPAT_DRUM=1)
#   v0691first 7998813 (the drum branch's first .flipkit, 0.6.91 before 0.6.4's ping-pong switch: COMPAT_DRUM=1
#   COMPAT_DRUM_EARLY=1)
#   v072 171eb1c (0.7.2, the drum screen in flipper itself: COMPAT_DRUM=1)
# The extras: "name:project|flip|plainflip:id=value,..." (real values). Which ones are decided changes (played
# differently by 0.7.0 on purpose) is the selftest's table (compat), not this list.
set -e
src=$1
out=$2
mkdir -p $out

gen() {  # gen <version> <engine> <extras>
  local v=$1
  rm -rf $out/$v
  $src/$v/build/flipper_compatgen_artefacts/Release/flipper_compatgen make $out/$v $2 "$3" | grep -E "selfReopen|selfRepeat"
  $src/$v/build/flipper_compatgen_artefacts/Release/flipper_compatgen params > $out/$v.params.txt  # (each version's table; tools/params_064.txt is v064's)
}

# the drum switch (keep tempo, the stretch keeping each hit's attack: 0.7.0's seam is a decided change)
drums="drums:project:sample_drums=1"
# the rack (0.5.0 on): the fold, resonance over 0.8 (LP, HP), the chorus at its defaults and low (decided);
# a flip with the rack at its defaults (the ping-pong rule); tape and grain echo (as before)
rack="fold:flip:fx_distort_type=4;reso:project:fx_filter_reso=0.95;resohp:project:fx_filter_type=2,fx_filter_reso=0.95"
rack="$rack;chorus:flip:fx_chorus_range=0.5,fx_chorus_mix=0.8;chorus_low:flip:fx_chorus_range=0.05,fx_chorus_mix=0.2"
rack="$rack;plain:plainflip:;tapeecho:project:fx_echo_mode=0"
# a flip with the digital echo (ping-pong as that version played it)
echoflip="echoflip:flip:fx_echo_on=1,fx_echo=0.4,fx_echo_mode=1,fx_echo_repeats=0.5,fx_echo_time=0"

gen v026 clean "$drums"
gen v030 clean "black:project:sample_engine=2;blackflip:flip:sample_engine=2"
gen v041 clean "black:project:sample_engine=2;grey:project:sample_engine=1;purple:flip:sample_engine=3"
gen v051 black "fold:flip:fx_distort_type=4;reso:project:fx_filter_reso=0.95;chorus:flip:fx_chorus_range=0.5,fx_chorus_mix=0.8;grey:project:sample_engine=1;purple:flip:sample_engine=3"
gen v061 grey "grain:project:fx_echo_mode=2,fx_echo_grain_pitch=5"
gen v063 black "echoms:project:fx_echo_sync=1,fx_echo_ms=200;$echoflip"
gen v064 grey "$drums;$rack;$echoflip;grain:project:fx_echo_mode=2,fx_echo_grain_pitch=5;echoms:project:fx_echo_sync=1,fx_echo_ms=200"
gen v0691drum black "kitgain:project:sample_gain=-2;$echoflip"
gen v0691first black "$echoflip"
gen v072 purple "kitgain:project:sample_gain=-2;$drums;$rack;$echoflip"
