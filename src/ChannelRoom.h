// CHANNELS: the room for an input in which every channel has its own place (surround and Atmos tracks, switch "Channels").
// Each input channel - L, C, Ls, Ltf ... - plays in the room from the direction of its loudspeaker, around the source:
//   echoes  -> ChannelEchoes: the Delay module with one line per channel; an echo plays where its channel plays
//   taps    -> ChannelTaps:   direct sound and first reflections of every channel (the later reflections are one set of
//                             taps for all channels, fed by the script)
//   tail    -> ChannelTails:  one reverb network per loudspeaker; each channel feeds the loudspeakers around its direction
// The script works out the geometry (chgeo in jsfx/Ahh.jsfx) and hands it over once per block as a Scene (ahh_chblock); per
// sample it calls echoes() and room() (ahh_chin, ahh_chroom - all three in src/ChannelRoomScript.cpp).
//
// Rationale (2026-12-24, user feedback from Bernd's testers, his decision "so wie bei altiverb xl"): with one source for the
// whole input, a sound panned to Ls had its reverb around the source in front. Reverb and delay must follow the input's
// channels, in every format up to 9.1.6.
// Rationale (2026-12-24, structure): a class of its own instead of more script. The script's memory is full at high sample
// rates, and a network per loudspeaker is the same small loop many times - that wants plain arrays.
#pragma once
#include "delay.h"
#include <array>
#include <cstdlib>
#include <memory>

namespace ahh {

// memory for delay lines: zeros, and a page costs nothing until something is written to it (calloc)
struct FreeMemory {
    void operator()(double* p) const { std::free(p); }
};
class RingBank {
public:
    void allocate(int count, int length);   // count rings of length samples each
    void clear();
    DelayLine line(int i) const { return { data.get() + (size_t)i * (size_t)length, length, (double)pos }; }
    double& now(int i) { return data.get()[(size_t)i * (size_t)length + (size_t)pos]; }
    double& ago(int i, int samples) {
        const int p = pos - samples;
        return data.get()[(size_t)i * (size_t)length + (size_t)(p < 0 ? p + length : p)];
    }
    void advance(int samples = 1) {
        pos += samples;
        if (pos >= length) pos -= length;
    }
    // for work in blocks (the length is a multiple of the block): where the next n samples go, and the n samples from
    // delay (at least n) before them - straight from the ring, or copied to tmp where they cross its end
    double* write(int i) { return &now(i); }
    const double* read(int i, int delay, int n, double* tmp) const;
    int size() const { return length; }

private:
    std::unique_ptr<double[], FreeMemory> data;
    int rings = 0, length = 0, pos = 0;
};

namespace channels {

constexpr int kMax = 16;      // input channels and loudspeakers, without the LFE (9.1.6 has 15)
constexpr int kTaps = 7;      // the direct sound and six first reflections
constexpr int kLines = 8;     // delay lines of one reverb network
constexpr int kStages = 6;    // biquads of a line's loop filter (octave bands, see fqdesign in the script)
constexpr int kDevice = 16;   // biquads of the source model's filter for the repeats
using PerChannel = std::array<double, kMax>;

struct Tap {
    double delay = 0;                     // samples
    double lowpass = 0, lowpassMix = 0;   // walls and air: one-pole coefficient, share of the unfiltered sound
    PerChannel gain {};                   // at each loudspeaker
};

// the lines of a network: the front loudspeakers use one set, the ones at the sides, behind and above another (as the two
// networks of "One source": a little darker behind)
struct Lines {
    double length[kLines] = {}, gain[kLines] = {}, allpassShare[kLines] = {};
    int allpass[2][kLines] = {};
    double filter[kLines][kStages * 5] = {};
};

struct TailScene {
    double preDelay = 0, level = 0, rearLevel = 1;
    int rearDelay = 1;   // the rear networks start a little later
    bool rear[kMax] = {};
    PerChannel share[kMax] = {};   // [input channel][loudspeaker]: how much of its reverb comes from there
    Lines lines[2];                // front, rear
    double spread = 1, mix = 0;    // the feedback matrix: cos and sin of its angle (Density)
    double lineAllpass = 0, diffuser = 0;
    int diffuserLength[4] = { 1, 1, 1, 1 };
    double lowpass = 0, lowpassMix = 0;                                            // a barrier in the way
    double boundary = 0, boundaryCoef = 0;                                         // bass near a surface
    double bodyLowCoef = 0, bodyLowGain = 0, bodyHighCoef = 0, bodyHighGain = 1;   // the source's directivity
    double drift = 0;                                                              // slow modulation of the lines (samples)
};

struct EchoScene {
    int lines = 0;            // positions of the pattern (plain and ping-pong: the channels themselves)
    int speaker[kMax] = {};   // where position p plays
    int next[kMax] = {};      // the position of the repeat after it
    int entry[kMax] = {};     // the position of a channel's first echo
    bool right[kMax] = {};    // position p uses the settings of R
    bool pingPong = false, travel = false;
    double filter[2][10] = {};   // low cut and high cut of L and R
    int type = 0;                // 0 clean, 1 tape, 2 analog, 3 lo-fi
    double typeCoef = 0;
    int typeHold = 1;
    int deviceStages = 0;   // the repeats through the source model's filter
    double device[kDevice][5] = {};
    double devicePeak = 1;
};
// the settings of the Delay that glide sample by sample: [0] L, [1] R
struct EchoNow {
    double send = 0, drive = 0;
    double time[2] = {}, feedback[2] = {}, level[2] = {};
};

struct Scene {
    int count = 0;   // channels = loudspeakers
    double srate = 48000;
    int frames = 1;        // samples until the next scene
    bool snap = false;     // take everything over at once (start, reset)
    bool motion = false;   // the source or the listener moves: straight ramps, no crossfades
    std::array<Tap, kTaps> taps[kMax];
    TailScene tail;
    EchoScene echo;
};

// what the room plays for one sample, per loudspeaker
struct Sound {
    PerChannel direct {}, early {}, tail {}, off {};   // (off: with the room switched off)
    double lfe = 0, lfeOff = 0;                        // the direct sound of all channels for the LFE
};

class ChannelEchoes {
public:
    void allocate(int count, double srate);
    void clear();
    void setScene(const EchoScene& s, double srate);
    // in: the channels; adds each echo to the channel it plays on
    void process(const PerChannel& in, const EchoNow& now, PerChannel& out);

private:
    double repeat(int p, int side, double x);
    EchoScene scene, waiting;
    bool change = false;   // another pattern waits until the echoes are faded out
    double gate = 1, gateStep = 0;
    RingBank rings;
    double biquad[kMax][4] = {}, tone[kMax][2] = {}, device[kMax][2 * kDevice] = {};
    int hold = 0;
};

// samples the reflections and the reverb work ahead, see ChannelTails
constexpr int kBlock = 16;
using Run = std::array<double, kBlock>;

class ChannelTaps {
public:
    void allocate(int count, double srate);
    void clear();
    void setScene(const Scene& s);
    void process(const RingBank& input, Sound& out);
    void roomOff(const RingBank& input, Sound& out);   // the channels with the room switched off

private:
    struct Voice {   // one tap as it sounds now
        double delay = 0, lowpass = 0, lowpassMix = 0, state = 0;
        PerChannel gain {};
        void take(const Tap& tap);
    };
    using Set = std::array<std::array<Voice, kTaps>, kMax>;
    bool glide(Voice& v, const Tap& to, double way, bool holds, int samples) const;
    static double wall(Voice& v, double x);
    void direct(Set& set, const RingBank& input, double level, Sound& out);
    void reflection(Voice& v, const Voice& before, const DelayLine& input, const double* gain);
    void reflections(const RingBank& input);

    struct Speeds {   // of the glides: normal, a tap that gets louder, motion
        double slow = 0, rise = 0, fast = 0;
    };
    Speeds perSample, perBlock;
    int count = 0, played = kBlock;
    double srate = 48000;
    Set now, old;
    std::array<Tap, kTaps> goal[kMax];
    PerChannel off[kMax] = {}, offGoal[kMax] = {};
    Run early[kMax] = {};
    double ramp[kMax][kTaps] = {};   // motion: how far a delay moves per sample
    bool directMoves = false, earlyMoves = false, motion = false;
    double directFade = 0, earlyFade = 0;   // what is left of the crossfade to another place (1 ... 0)
};

// Rationale (2026-12-24, performance): the tail works kBlock samples ahead. Nothing in it comes back sooner than that - the
// pre-delay is at least the way to the listener, the lines and allpasses are longer - so whole runs of samples go through
// each loop instead of one at a time. Measured in 9.1.6: see the CPU table in ahh_stand.md.
class ChannelTails {
public:
    void allocate(int count, double srate);
    void clear();
    void setScene(const Scene& s);
    void process(const RingBank& input, Sound& out);

private:
    struct Drift {   // the slow random movement of a line
        double target = 0, smooth = 0, value = 0, before = 0;
        int left = 0;
    };
    void block(const RingBank& input);
    void glide();
    void fadeGains();
    void feed(const RingBank& input);   // pre-delay, filters and diffusers: fills front and rear
    void network(int speaker);
    double random();

    int count = 0, played = kBlock;
    TailScene now, goal;
    // a crossfade from one room to the next: the lengths before it, and its gains in this block
    double oldLength[2][kLines] = {}, oldPreDelay = 0;
    int oldDiffuser[4] = { 1, 1, 1, 1 };
    double fade = 0, fadeStep = 0;
    Run fadeIn {}, fadeOut {};
    // glides: the speed of a value per block, what level and shares had before this block
    double slow = 0, rise = 0, lineSlow = 0, driftCoef = 0;
    double lengthBefore[2][kLines] = {}, preDelayBefore = 0, levelBefore = 0;
    PerChannel shareBefore[kMax] = {};
    bool moving = false;
    double filter[2][kStages][5][kLines] = {};   // the loop filters, side by side for the vector unit
    double filterState[kMax][kStages][2][kLines] = {};
    double wallState[kMax] = {}, boundaryState[kMax] = {}, lowState[kMax] = {}, highState[kMax] = {};
    Run front[kMax] = {}, rear[kMax] = {}, sound[kMax] = {};
    RingBank lines, allpasses, diffusers, rearFeed;
    double stretch[kMax][kLines] = {};   // every loudspeaker has slightly different lines
    Drift drifts[2][kLines];
    double srate = 48000;
    uint32_t seed = 1;
};

}   // namespace channels

class ChannelRoom {
public:
    void prepare(double srate, int count);   // allocates; does nothing when it already fits
    void clear();
    void setScene(const channels::Scene& s);
    // First the inputs of this sample: x = the channels as they go into the room, send = as they go into the Delay (its own
    // level is in echo). Returns the channels with their echoes.
    const channels::PerChannel& echoes(const channels::PerChannel& x, const channels::PerChannel& send,
                                       const channels::EchoNow* echo);
    // then the room (on) and what plays while it is switched off (off: Sound::off and lfeOff); both during the fade between them
    const channels::Sound& room(bool on, bool off);

private:
    int count = 0;
    double srate = 0;
    RingBank input;
    channels::PerChannel heard {};
    channels::ChannelEchoes delay;
    channels::ChannelTaps taps;
    channels::ChannelTails tails;
    channels::Sound sound;
};

}   // namespace ahh
