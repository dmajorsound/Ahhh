// What the plug-in script declares about itself: its name, its sliders (= the host parameters) and its channel pins.
// The values are generated from the script (gen/gen_meta.cpp, written by tools/transpile.py) - never edited by hand.
#pragma once
namespace ahh {
// one slider line of the script: its number (1-based), default, range, step, label, whether it is hidden from the
// host's generic list, and for a list slider its entries ("A|B|C", else null)
struct SliderInfo {
    int idx;
    double def, lo, hi, step;
    const char* label;
    bool hidden;
    const char* enums;
};
extern const char* kDesc;             // the script's "desc:" line
extern const SliderInfo kSliders[];   // all sliders, in the order of the script = the order of the host parameters
extern const int kNumSliders;
extern const int kNumInPins, kNumOutPins;   // in_pin / out_pin lines of the JSFX (2 when it declares none)
}   // namespace ahh
