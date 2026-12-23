// The engine: runs the generated code (gen/, made from the plug-in script by tools/transpile.py) the way REAPER runs a
// JSFX - @init once (and again when the sample rate or block size changes), @slider after a parameter change, @block
// and @sample for the audio, @serialize for the state, @gfx for the window. PluginProcessor owns one Engine and calls
// it from the audio thread; the editor calls runGfx from the message thread. Audio, state and @init hold the processor's
// engine lock; @gfx runs without it, at the same time as the audio (as in REAPER), so a slow window never stops the sound.
// What both sides may call or write: see tools/check_threads.py and "gbusy" in the script.
#pragma once
#include "gen.h"
#include "meta.h"
#include <memory>
#include <atomic>
#include <functional>

namespace ahh {

// what the host tells about its transport for one block (play state as in REAPER: 0 stopped, 1 playing, 5 recording)
struct TimeInfo {
    double tempo = 120, position = 0, beat = 0;
    int playState = 1;
    int tsNum = 4, tsDenom = 4;
};

class Engine : public HostCallbacks {
public:
    Engine();
    ~Engine() override = default;

    void setSampleRate(double sr);   // a new sample rate or block size makes @init run again before the next block
    void setBlockSize(int bs);
    // slider by JSFX number (1-based), from the host / GUI side of the plugin
    void setSlider(int n, double v);
    void reset();   // a fresh script instance: sliders at their defaults, @init pending
    double getSlider(int n) const { return gen->sl[n]; }

    // one audio block: in / out are channel pointers (nIn, nOut channels, frames samples each). processT serves hosts
    // that work in float as well as in double; the script itself always computes in double.
    void process(const double* const* in, double* const* out, int nIn, int nOut, int frames, const TimeInfo& ti);
    template <class Real>
    void processT(const Real* const* in, Real* const* out, int nIn, int nOut, int frames, const TimeInfo& ti);

    // @init must have run before @serialize or @gfx see the script (REAPER always runs it first). A host may ask for
    // the state or open the editor before the first audio block; these make sure of it. Call them with the engine lock.
    bool needsInit() const { return mustInit; }
    void ensureInit() {
        if (mustInit) init();
    }

    // @serialize: the whole state as the script writes it (sliders, snapshots, view options) - a list of floats
    std::vector<float> saveState();
    // keepView: a preset is loaded into a running instance - the view (Basic / Expert, tabs, folded modules, sizes)
    // stays as it is; everything that sounds comes from the preset. A project load restores the view too.
    void loadState(const std::vector<float>& data, bool keepView = false);

    // @gfx (message thread): one frame of the user interface, drawn through the backend b into a w x h window
    void runGfx(GfxBackend* b, int w, int h);

    // the delay the script reports (pdc_delay, in samples) - passed on to the host for delay compensation
    int latency() const {
        const double d = gen->v_pdc_delay;
        return d > 0 ? (int)d : 0;
    }
    // when the host (automation, its own parameter window) last moved slider n, in ms of the high-resolution clock;
    // 0 = never. Written by the audio thread, read by the editor (the automation note in the footer)
    std::atomic<double> hostMoveMs[257] = {};
    int hostFormat = 0;   // the track's format as the script numbers it (1 5.1 ... 8 9.1.6; 0 stereo / unknown)
    // channels of the track's input bus (1 mono, 2 stereo, 6 5.1; 0 = unknown): the script's input meters
    int inputChannels = 0;
    // the host renders offline (an export): the script leaves out what is only for listening in, solo and Hear
    bool offline = false;

    // notifications from the script (slider_automate / sliderchange) -> plugin
    std::function<void(int, int)> onAutomate;
    std::function<void(int)> onChanged;

    std::unique_ptr<Gen> gen;   // the script instance: all its variables, its memory and its sections

private:
    void init();   // runs @init with the current sample rate and block size
    void sliderAutomate(int idx, int touchMode) override {
        if (onAutomate) onAutomate(idx, touchMode);
    }
    void sliderChanged(int idx) override {
        if (onChanged) onChanged(idx);
    }
    double srate = 48000;
    int blockSize = 256;
    // pending work: @init / @slider before the next block, and the drawing state of a fresh @gfx
    bool mustInit = true, mustSlider = true, gfxMustInit = true;
};

}   // namespace ahh
