#!/bin/bash
# Scaling test: draws the main views offscreen at 100 / 125 / 150 / 200 % (window 760 x 574 times the scale), logs every
# text and filled area of the last frame and runs tools/check_layout.py over the logs (overlaps, cut or covered texts).
# Needs the offscreen renderer of the test bench ("ahhtools shot" in test/bench: the engine and the window code
# without a host), built from the current sources:
#     tools/check_scales.sh test/bench/build/ahhtools_artefacts/Release/ahhtools [out dir]
# DARK=1 draws the dark look, SCALES="100 150" limits the scales, KNOWN=test/layout_known.txt fails only on new findings.
# Clicks are in the 760-wide design space, so one list of views serves every scale.
set -e
R="$1"; OUT="${2:-/tmp/ahh_scales}"; HERE="$(cd "$(dirname "$0")" && pwd)"
[ -x "$R" ] || { echo "usage: $0 <ahhtools> [out dir]"; exit 1; }
rm -rf "$OUT"; mkdir -p "$OUT"
L="click 687 16"; E="click 204 17"; F="click 136 17;click 150 205"; P="click 316 19;click 601 46"
# name | track format (0 = stereo) | clicks | input channels (Channels: a surround input; none = a stereo source)
VIEWS=(
  "basic|0|idle 2"
  "basic3d|0|click 655 110"
  "basic_nolabels|0|$L"
  "basic51|1|click 115 17"
  "basic916|8|$F"
  "basic916_3d|8|$F;click 706 110"
  "presets|0|click 316 19"
  "presets_surround|8|$P"
  "travel_basic|8|$P;click 310 433"
  "expert|0|$E"
  "expert916|8|$F;$E"
  "expert_travel|8|$P;click 310 433;$E"
  "expert_delay|8|$P;click 310 433;$E;click 205 301"
  "expert_output|8|$F;$E;click 715 301"
  "expert_all|0|$E;click 180 33"
  "note51|0|click 115 17;$E"
  "help|0|click 477 47"
  "learn|0|click 238 17"
  "linked|0|set 167 1;click 390 105"
  "linked916|8|$F;set 167 1"
  "linked51|1|click 115 17;set 167 1;$E;click 295 268"
  "linked_all|0|set 167 1;$E;click 180 33"
  "channels51|1|set 136 1|6"
  "channels51_expert|1|set 136 1;$E|6"
  "channels51_learn|1|set 136 1;click 238 17|6"
  "channels916_all|8|set 136 8;$E;click 180 33|16"
  "channels916_delay|8|set 136 8;$E;set 65 1;click 205 301|16"
  "channels916_3d|8|set 136 8;$E;click 234 53|16"
)
# linked rooms (slider 167): the other tracks of the group, two of them at the same place
export AHH_TEST_LINK="Dialogue 1;Foley 1.2 3.1;Atmo 4.4 4.1;Steps 4.4 4.1"
for S in ${SCALES:-100 125 150 200}; do
  W=$((760 * S / 100)); H=$((574 * S / 100))
  for V in "${VIEWS[@]}"; do
    IFS='|' read -r N FMT C INCH <<< "$V"
    env ${INCH:+AHH_TEST_INCH=$INCH} AHH_TEST_HOSTFMT=$FMT AHH_TEST_NOBROWSER=1 AHH_TEST_TEXTLOG="$OUT/${N}_$S.txt" \
      "$R" shot "$OUT/${N}_$S.png" $W $H ${DARK:-0} "$C;idle 6" >/dev/null 2>&1 || echo "FAILED $N $S"
  done
done
# KNOWN=file: findings listed there were looked at and accepted; the script then fails (exit 1) on any new one
python3 "$HERE/check_layout.py" ${KNOWN:+--known "$KNOWN"} "$OUT"/*.txt | grep -v " ok$"
exit "${PIPESTATUS[0]}"
