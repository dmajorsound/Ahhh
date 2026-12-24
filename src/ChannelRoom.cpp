// Channels: see ChannelRoom.h.
#include "ChannelRoom.h"
#include "simd.h"
#include <algorithm>
#include <cmath>

namespace ahh {

void RingBank::allocate(int count, int samples) {
    rings = count;
    length = samples;
    pos = 0;
    data.reset(static_cast<double*>(std::calloc((size_t)count * (size_t)samples, sizeof(double))));
}
void RingBank::clear() {
    if (data) allocate(rings, length);   // (fresh zeros: faster than overwriting many megabytes)
}

const double* RingBank::read(int i, int delay, int n, double* tmp) const {
    const double* ring = data.get() + (size_t)i * (size_t)length;
    int from = pos - delay;
    if (from < 0) from += length;
    if (from + n <= length) return ring + from;
    for (int k = 0; k < n; k++) tmp[k] = ring[from + k < length ? from + k : from + k - length];
    return tmp;
}

namespace channels {
namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kHalf = 0.70710678118654752;

double smoothing(double seconds, double srate) { return 1.0 - std::exp(-1.0 / (seconds * srate)); }

// equal power along a smoothstep (as the scene crossfade of the script): x = 0 ... 1
double fadeInGain(double x) { return std::sin(x * x * (3.0 - 2.0 * x) * 0.5 * kPi); }
double fadeOutGain(double x) { return std::cos(x * x * (3.0 - 2.0 * x) * 0.5 * kPi); }

inline double biquad(double x, const double* c, double* z) {
    const double y = c[0] * x + z[0];
    z[0] = c[1] * x - c[3] * y + z[1];
    z[1] = c[2] * x - c[4] * y;
    return y;
}
// tanh, close enough for a tape (the script's tnr)
inline double saturate(double u) {
    u = std::min(3.0, std::max(-3.0, u));
    return u * (27.0 + u * u) / (27.0 + 9.0 * u * u);
}
// keeps a feedback loop from running away
inline double tamed(double x) { return x / (1.0 + 0.1 * x * x); }

// a value on its way to its goal; false when it has arrived
inline bool approach(double& value, double goal, double speed) {
    const double d = goal - value;
    if (std::fabs(d) < 1e-9) {
        value = goal;
        return false;
    }
    value += d * speed;
    return true;
}

}   // namespace

// ---------------------------------------------------------------- echoes

void ChannelEchoes::allocate(int, double srate) {
    rings.allocate(kMax, (int)std::ceil(srate * 4.05) + 32);
    gateStep = 1.0 / (0.010 * srate);
}
void ChannelEchoes::clear() {
    rings.clear();
    std::fill_n(&biquad[0][0], kMax * 4, 0.0);
    std::fill_n(&tone[0][0], kMax * 2, 0.0);
    std::fill_n(&device[0][0], kMax * 2 * kDevice, 0.0);
}
void ChannelEchoes::setScene(const EchoScene& s, double) {
    waiting = s;
    // another way around the loudspeakers: only after the echoes are faded out (10 ms), everything else at once
    change = s.lines != scene.lines || s.pingPong != scene.pingPong || s.travel != scene.travel ||
             !std::equal(s.speaker, s.speaker + kMax, scene.speaker) || !std::equal(s.next, s.next + kMax, scene.next) ||
             !std::equal(s.entry, s.entry + kMax, scene.entry);
    if (!change) scene = s;
}

// one echo on its way through the loop: low cut, high cut, the delay's type, the source model's filter
double ChannelEchoes::repeat(int p, int side, double x) {
    const double* cut = scene.filter[side];
    x = channels::biquad(channels::biquad(x, cut, biquad[p]), cut + 5, biquad[p] + 2);
    double* t = tone[p];
    if (scene.type == 1) {
        t[0] = x + (t[0] - x) * scene.typeCoef;
        x = saturate(1.4 * t[0]) / 1.4;
    } else if (scene.type == 2) {
        t[0] = x + (t[0] - x) * scene.typeCoef;
        t[1] = t[0] + (t[1] - t[0]) * scene.typeCoef;
        x = t[1] / (1.0 + 0.25 * t[1] * t[1]);
    } else if (scene.type == 3) {
        if (hold == 0) t[0] = (x < 0 ? -1.0 : 1.0) * std::floor(std::fabs(x) * 512.0) / 512.0;
        x = t[0];
    }
    if (scene.deviceStages > 0) {
        for (int i = 0; i < scene.deviceStages; i++) x = channels::biquad(x, scene.device[i], device[p] + 2 * i);
        x *= scene.devicePeak;
    }
    return x;
}

// Every position of the pattern has a line. What comes out of it plays on the position's loudspeaker and goes into the line of
// the next position - itself (plain), the mirrored channel (ping-pong) or the next one of the pattern (travel).
void ChannelEchoes::process(const PerChannel& in, const EchoNow& now, PerChannel& out) {
    if (change) {
        gate -= gateStep;
        if (gate <= 0.0) {
            gate = 0.0;
            scene = waiting;
            change = false;
        }
    } else if (gate < 1.0) gate = std::min(1.0, gate + gateStep);
    if (++hold >= scene.typeHold) hold = 0;

    double heard[kMax] = {}, write[kMax] = {};
    const double longest = rings.size() - 16.0;
    DelayReader reader;
    for (int p = 0; p < scene.lines; p++)
        reader.read(rings.line(p), std::min(longest, std::max(2.0, now.time[scene.right[p]])), true, &heard[p]);
    reader.finish();
    const double both = std::sqrt(now.feedback[0] * now.feedback[1]);
    for (int p = 0; p < scene.lines; p++) {
        const int side = scene.right[p];
        const double echo = repeat(p, side, heard[p]);
        out[(size_t)scene.speaker[p]] += echo * now.level[side] * gate;
        // Ping-pong: left -> right at full level, back with the feedback, so that Feedback sets how often a pair repeats (as
        // the stereo ping-pong of the script)
        const bool crosses = scene.pingPong && scene.next[p] != p && side == 0;
        const double feedback = scene.pingPong ? (crosses ? 1.0 : both) : now.feedback[side];
        write[scene.next[p]] += tamed(echo * feedback);
    }
    for (int i = 0; i < kMax; i++) write[scene.entry[i]] += in[(size_t)i] * now.send;
    for (int p = 0; p < scene.lines; p++) {
        double x = write[p];
        if (now.drive > 0.0001) {
            const double k = 1.0 + 4.0 * now.drive;
            x = saturate(k * x) / k;
        }
        rings.now(p) = x;
    }
    rings.advance();
}

// ---------------------------------------------------------------- direct sound and first reflections

void ChannelTaps::allocate(int n, double sampleRate) {
    count = n;
    srate = sampleRate;
    perSample = { smoothing(0.03, srate), smoothing(0.12, srate), smoothing(0.012, srate) };
    perBlock = { smoothing(0.03, srate / kBlock), smoothing(0.12, srate / kBlock), smoothing(0.012, srate / kBlock) };
    clear();
}
void ChannelTaps::clear() {
    for (auto* set : { &now, &old })
        for (auto& channel : *set)
            for (Voice& v : channel) v.state = 0;
    directFade = earlyFade = 0;
    played = kBlock;
}

void ChannelTaps::Voice::take(const Tap& tap) {
    delay = tap.delay;
    lowpass = tap.lowpass;
    lowpassMix = tap.lowpassMix;
    gain = tap.gain;
}

void ChannelTaps::setScene(const Scene& s) {
    count = s.count;
    motion = s.motion;
    directMoves = earlyMoves = true;
    bool jumps = false;
    for (int i = 0; i < count; i++) {
        // room off: a panner - the direct sound's loudspeakers at constant power, without distance
        const PerChannel& g = s.taps[i][0].gain;
        double power = 0;
        for (double v : g) power += v * v;
        const double norm = power > 1e-18 ? 1.0 / std::sqrt(power) : 0.0;
        for (size_t k = 0; k < kMax; k++) offGoal[i][k] = g[k] * norm;
        for (size_t t = 0; t < kTaps; t++) {
            goal[i][t] = s.taps[i][t];
            // (a reflection is worked out kBlock samples ahead)
            if (t > 0) goal[i][t].delay = std::max(goal[i][t].delay, kBlock + 8.0);
            const double way = goal[i][t].delay - now[(size_t)i][t].delay;
            jumps = jumps || std::fabs(way) > srate / 343.0;   // one meter
            ramp[i][t] = way / s.frames;
        }
    }
    if (s.snap) {
        for (int i = 0; i < count; i++) {
            off[i] = offGoal[i];
            for (size_t t = 0; t < kTaps; t++) {
                now[(size_t)i][t].take(goal[i][t]);
                now[(size_t)i][t].state = 0;
            }
        }
        directFade = earlyFade = 0;
        return;
    }
    // A place more than a meter away: the old taps fade out where they are, the new ones fade in - nothing sweeps in pitch.
    // While that lasts, delays hold still (the next scene starts the next fade).
    if (jumps && !motion && directFade <= 0 && earlyFade <= 0) {
        old = now;
        for (int i = 0; i < count; i++)
            for (size_t t = 0; t < kTaps; t++) now[(size_t)i][t].take(goal[i][t]);
        directFade = earlyFade = 1;
    }
}

// one step of a tap towards its goal, samples long; false when it has arrived
bool ChannelTaps::glide(Voice& v, const Tap& to, double way, bool holds, int samples) const {
    const auto& [slow, rise, fast] = samples == 1 ? perSample : perBlock;
    bool moves = false;
    if (motion) {
        v.delay += way * samples;
        moves = true;
    } else if (!holds) moves = approach(v.delay, to.delay, slow);
    else moves = true;
    moves = approach(v.lowpass, to.lowpass, slow) || moves;
    moves = approach(v.lowpassMix, to.lowpassMix, slow) || moves;
    for (size_t k = 0; k < (size_t)count; k++)   // (a reflection that gets louder comes in gently)
        moves = approach(v.gain[k], to.gain[k], motion ? fast : (to.gain[k] > v.gain[k] ? rise : slow)) || moves;
    return moves;
}

inline double ChannelTaps::wall(Voice& v, double x) {   // walls and air
    v.state = x + (v.state - x) * v.lowpass;
    return v.state + (x - v.state) * v.lowpassMix;
}

// the direct sound of every channel, sample by sample: with the source on the listener it is only one sample old
void ChannelTaps::direct(Set& set, const RingBank& input, double level, Sound& out) {
    double x[kMax] = {};
    DelayReader reader;
    for (int i = 0; i < count; i++) reader.read(input.line(i), std::max(1.0, set[(size_t)i][0].delay), false, &x[i]);
    reader.finish();
    for (int i = 0; i < count; i++) {
        Voice& v = set[(size_t)i][0];
        const double y = wall(v, x[i]) * level;
        double power = 0;
        for (size_t k = 0; k < (size_t)count; k++) {
            out.direct[k] += y * v.gain[k];
            power += v.gain[k] * v.gain[k];
        }
        // the LFE hears C as it is and the others 3 dB down: a voice in the middle of L and R is as loud there as one on C
        out.lfe += y * std::sqrt(power) * (i == 2 ? 1.0 : kHalf);
    }
}

// one reflection of one channel for the next kBlock samples; gain: its level from sample to sample during a crossfade
void ChannelTaps::reflection(Voice& v, const Voice& before, const DelayLine& input, const double* gain) {
    double x[kBlock];
    if (std::fabs(v.delay - before.delay) < 0.5) delayReadBlock(input, before.delay, v.delay, x, kBlock);
    else {   // (fast motion: every sample its own place)
        DelayReader reader;
        DelayLine l = input;
        for (int n = 0; n < kBlock; n++) {
            l.w = input.w + n < (double)input.n ? input.w + n : input.w + n - (double)input.n;
            reader.read(l, before.delay + (v.delay - before.delay) * (n + 1) / kBlock, false, &x[n]);
        }
        reader.finish();
    }
    for (int n = 0; n < kBlock; n++) x[n] = wall(v, x[n]) * (gain ? gain[n] : 1.0);
    for (size_t k = 0; k < (size_t)count; k++) {
        const double from = before.gain[k], step = (v.gain[k] - from) / kBlock;
        if (from < 1e-7 && v.gain[k] < 1e-7) continue;
        for (int n = 0; n < kBlock; n++) early[k][(size_t)n] += (from + step * (n + 1)) * x[n];
    }
}

void ChannelTaps::reflections(const RingBank& input) {
    for (auto& run : early) run.fill(0.0);
    double in[kBlock], out[kBlock];
    const bool fading = earlyFade > 0;
    if (fading)
        for (int n = 0; n < kBlock; n++) {
            const double done = std::min(1.0, 1.0 - earlyFade + n / (0.08 * srate));
            in[n] = fadeInGain(done);
            out[n] = fadeOutGain(done);
        }
    bool moves = false;
    for (int i = 0; i < count; i++)
        for (size_t t = 1; t < kTaps; t++) {
            Voice& v = now[(size_t)i][t];
            const Voice before = v;
            if (earlyMoves) moves = glide(v, goal[i][t], ramp[i][t], fading, kBlock) || moves;
            reflection(v, before, input.line(i), fading ? in : nullptr);
            Voice& w = old[(size_t)i][t];
            if (fading) reflection(w, w, input.line(i), out);
        }
    earlyMoves = moves;
    earlyFade = std::max(0.0, earlyFade - kBlock / (0.08 * srate));
}

void ChannelTaps::process(const RingBank& input, Sound& out) {
    if (directMoves) {
        bool moves = false;
        for (int i = 0; i < count; i++) moves = glide(now[(size_t)i][0], goal[i][0], ramp[i][0], directFade > 0, 1) || moves;
        directMoves = moves;
    }
    if (directFade > 0) {
        direct(now, input, fadeInGain(1.0 - directFade), out);
        direct(old, input, fadeOutGain(1.0 - directFade), out);
        directFade = std::max(0.0, directFade - 1.0 / (0.08 * srate));
    } else direct(now, input, 1.0, out);

    if (played >= kBlock) {
        reflections(input);
        played = 0;
    }
    for (size_t k = 0; k < (size_t)count; k++) out.early[k] = early[k][(size_t)played];
    played++;
}

void ChannelTaps::roomOff(const RingBank& input, Sound& out) {
    for (int i = 0; i < count; i++) {
        const DelayLine l = input.line(i);
        const int p = (int)l.w - 1;   // (one sample late, as the direct sound)
        const double x = l.b[p < 0 ? p + l.n : p];
        for (size_t k = 0; k < (size_t)count; k++) {
            approach(off[i][k], offGoal[i][k], perSample.slow);
            out.off[k] += x * off[i][k];
        }
        out.lfeOff += x * (i == 2 ? 1.0 : kHalf);
    }
}

// ---------------------------------------------------------------- reverb tail

void ChannelTails::allocate(int n, double sampleRate) {
    count = n;
    srate = sampleRate;
    const auto whole = [&](double seconds) { return ((int)std::ceil(srate * seconds) / kBlock + 3) * kBlock; };
    lines.allocate(n * kLines, whole(0.31));
    allpasses.allocate(n * kLines * 2, whole(0.0125));
    diffusers.allocate(n * 4, whole(0.036));
    rearFeed.allocate(n, whole(0.012));
    const double blocks = srate / kBlock;
    fadeStep = 1.0 / (0.08 * srate);
    slow = smoothing(0.03, blocks);
    rise = smoothing(0.12, blocks);
    lineSlow = smoothing(0.15, blocks);
    driftCoef = smoothing(0.15, blocks);
    // Rationale (2026-12-24, sound): the networks of two loudspeakers must not ring at the same frequencies, or the tail would
    // lean together. Up to +-3.5 % per line, up and down in turn: the decay stays that of the room (the filters are shared).
    for (int s = 0; s < kMax; s++)
        for (int k = 0; k < kLines; k++) {
            const double golden = std::fmod((s * kLines + k + 1) * 0.61803398875, 1.0);
            stretch[s][k] = 1.0 + 0.035 * (2.0 * golden - 1.0);
        }
    clear();
}
void ChannelTails::clear() {
    lines.clear();
    allpasses.clear();
    diffusers.clear();
    rearFeed.clear();
    std::fill_n(&filterState[0][0][0][0], kMax * kStages * 2 * kLines, 0.0);
    for (auto* state : { wallState, boundaryState, lowState, highState }) std::fill_n(state, kMax, 0.0);
    fade = 0;
    played = kBlock;
    seed = 1;
    for (auto& bank : drifts)
        for (Drift& d : bank) d = {};
}
double ChannelTails::random() {
    seed = (uint32_t)(((uint64_t)seed * 16807u) % 2147483647u);
    return seed / 2147483647.0;
}

void ChannelTails::setScene(const Scene& s) {
    count = s.count;
    goal = s.tail;
    goal.preDelay = std::max(goal.preDelay, kBlock + 8.0);
    moving = true;
    if (s.snap) {
        now = goal;
        fade = 0;
        for (int b = 0; b < 2; b++) {
            std::copy_n(now.lines[b].length, kLines, lengthBefore[b]);
            for (int st = 0; st < kStages; st++)
                for (int c = 0; c < 5; c++)
                    for (int k = 0; k < kLines; k++) filter[b][st][c][k] = now.lines[b].filter[k][st * 5 + c];
        }
        return;
    }
    std::copy_n(goal.rear, kMax, now.rear);
    now.rearDelay = goal.rearDelay;
    for (int b = 0; b < 2; b++) {
        std::copy_n(goal.lines[b].allpassShare, kLines, now.lines[b].allpassShare);
        for (int a = 0; a < 2; a++) std::copy_n(goal.lines[b].allpass[a], kLines, now.lines[b].allpass[a]);
    }
    if (fade > 0) return;
    // another room: old and new lengths crossfade (80 ms), small steps glide
    bool jumps = std::fabs(goal.preDelay - now.preDelay) > srate / 343.0 && !s.motion;
    for (int b = 0; b < 2; b++)
        for (int k = 0; k < kLines; k++)
            jumps = jumps || std::fabs(goal.lines[b].length[k] - now.lines[b].length[k]) > 0.003 * srate;
    for (int a = 0; a < 4; a++) jumps = jumps || goal.diffuserLength[a] != now.diffuserLength[a];
    if (!jumps) return;
    for (int b = 0; b < 2; b++) {
        std::copy_n(now.lines[b].length, kLines, oldLength[b]);
        std::copy_n(goal.lines[b].length, kLines, now.lines[b].length);
        std::copy_n(goal.lines[b].length, kLines, lengthBefore[b]);
    }
    oldPreDelay = now.preDelay;
    now.preDelay = goal.preDelay;
    std::copy_n(now.diffuserLength, 4, oldDiffuser);
    std::copy_n(goal.diffuserLength, 4, now.diffuserLength);
    fade = 1;
}

// one step per block; what is heard as a level (level, shares, delays) moves in a straight line through the block
void ChannelTails::glide() {
    bool still = true;
    const auto to = [&](double& value, double aim, double speed) { still = !approach(value, aim, speed) && still; };
    to(now.level, goal.level, goal.level > now.level ? rise : slow);
    to(now.rearLevel, goal.rearLevel, slow);
    to(now.spread, goal.spread, slow);
    to(now.mix, goal.mix, slow);
    to(now.lineAllpass, goal.lineAllpass, slow);
    to(now.diffuser, goal.diffuser, slow);
    to(now.lowpass, goal.lowpass, slow);
    to(now.lowpassMix, goal.lowpassMix, slow);
    to(now.boundary, goal.boundary, slow);
    to(now.boundaryCoef, goal.boundaryCoef, slow);
    to(now.bodyLowCoef, goal.bodyLowCoef, slow);
    to(now.bodyLowGain, goal.bodyLowGain, slow);
    to(now.bodyHighCoef, goal.bodyHighCoef, slow);
    to(now.bodyHighGain, goal.bodyHighGain, slow);
    to(now.drift, goal.drift, slow);
    if (fade <= 0) to(now.preDelay, goal.preDelay, slow);
    for (int b = 0; b < 2; b++)
        for (int k = 0; k < kLines; k++) {
            if (fade <= 0) to(now.lines[b].length[k], goal.lines[b].length[k], lineSlow);
            to(now.lines[b].gain[k], goal.lines[b].gain[k], slow);
            for (int st = 0; st < kStages; st++)
                for (int c = 0; c < 5; c++) to(filter[b][st][c][k], goal.lines[b].filter[k][st * 5 + c], slow);
        }
    for (int i = 0; i < count; i++)
        for (size_t s = 0; s < (size_t)count; s++) to(now.share[i][s], goal.share[i][s], slow);
    moving = !still || fade > 0;
}

// the gains of the crossfade in this block
void ChannelTails::fadeGains() {
    for (size_t n = 0; n < kBlock; n++) {
        const double done = std::min(1.0, 1.0 - fade + (double)n * fadeStep);
        fadeIn[n] = fadeInGain(done);
        fadeOut[n] = fadeOutGain(done);
    }
}

void ChannelTails::feed(const RingBank& input) {
    const bool fading = fade > 0;
    double tmp[kBlock], tmpOld[kBlock];
    for (int i = 0; i < count; i++) {
        Run& y = front[i];
        delayReadBlock(input.line(i), now.preDelay, now.preDelay, y.data(), kBlock);
        if (preDelayBefore != now.preDelay || fading) {
            Run before;
            const double from = fading ? oldPreDelay : preDelayBefore;
            delayReadBlock(input.line(i), from, from, before.data(), kBlock);
            for (size_t n = 0; n < kBlock; n++) {
                const double in = fading ? fadeIn[n] : (double)(n + 1) / kBlock, out = fading ? fadeOut[n] : 1.0 - in;
                y[n] = y[n] * in + before[n] * out;
            }
        }
        // the way into the reverb, as in the script: barrier, surfaces near the source, the source's directivity
        for (double& x : y) {
            wallState[i] = x + (wallState[i] - x) * now.lowpass;
            x = wallState[i] + (x - wallState[i]) * now.lowpassMix;
            boundaryState[i] += (x - boundaryState[i]) * now.boundaryCoef;
            x += boundaryState[i] * now.boundary;
            lowState[i] += (x - lowState[i]) * now.bodyLowCoef;
            highState[i] += (x - highState[i]) * now.bodyHighCoef;
            x += lowState[i] * now.bodyLowGain;
            x = highState[i] + (x - highState[i]) * now.bodyHighGain;
        }
        for (int a = 0; a < 4; a++) {
            const int ring = i * 4 + a;
            const double* held = diffusers.read(ring, now.diffuserLength[a], kBlock, tmp);
            const double* old = diffusers.read(ring, oldDiffuser[a], kBlock, tmpOld);
            double* to = diffusers.write(ring);
            for (size_t n = 0; n < kBlock; n++) {
                const double h = fading ? held[n] * fadeIn[n] + old[n] * fadeOut[n] : held[n];
                const double w = y[n] - now.diffuser * h;
                to[n] = w;
                y[n] = h + now.diffuser * w;
            }
        }
        std::copy_n(y.data(), kBlock, rearFeed.write(i));
        std::copy_n(rearFeed.read(i, now.rearDelay, kBlock, tmp), kBlock, rear[i].data());
    }
    preDelayBefore = now.preDelay;
    diffusers.advance(kBlock);
    rearFeed.advance(kBlock);
}

// One loudspeaker's reverb: 8 lines with two allpasses and a loop filter each, a lossless feedback matrix (the same network as
// the script's, see there for the why).
void ChannelTails::network(int s) {
    const int b = now.rear[s] ? 1 : 0;
    const Lines& set = now.lines[b];
    double run[kLines][kBlock], tmp[kBlock];
    for (int k = 0; k < kLines; k++) {
        const int line = s * kLines + k;
        double* y = run[k];
        // (neighbors take the movement of different lines: never in step)
        const Drift& d = drifts[b][(k + s) % kLines];
        delayReadBlock(lines.line(line), lengthBefore[b][k] * stretch[s][k] + now.drift * d.before,
                       set.length[k] * stretch[s][k] + now.drift * d.value, y, kBlock);
        if (fade > 0) {
            const double from = oldLength[b][k] * stretch[s][k] + now.drift * d.value;
            delayReadBlock(lines.line(line), from, from, tmp, kBlock);
            for (int n = 0; n < kBlock; n++) y[n] = y[n] * fadeIn[(size_t)n] + tmp[n] * fadeOut[(size_t)n];
        }
        double g = now.lineAllpass * set.allpassShare[k];
        for (int a = 0; a < 2; a++, g = -g) {   // (the second one with the other sign)
            const double* held = allpasses.read(line * 2 + a, set.allpass[a][k], kBlock, tmp);
            double* to = allpasses.write(line * 2 + a);
            for (int n = 0; n < kBlock; n++) {
                const double h = held[n], w = y[n] - g * h;
                to[n] = w;
                y[n] = h + g * w;
            }
        }
    }

    // Rationale (2026-12-24, level): channels that carry the same sound must not add up as voltages in the reverb (+3 dB for a
    // voice between L and R). So each of up to 8 channels goes into the lines with its own pattern of signs - the rows of a
    // Hadamard matrix, all at right angles to each other: feed collects the channels row by row, the butterflies further down
    // turn the rows into the lines.
    double feed[kLines][kBlock] = {};
    const double level = (now.rear[s] ? now.rearLevel : 1.0) * 0.35355339059;
    for (int i = 0; i < count; i++) {
        const Run& x = now.rear[s] ? rear[i] : front[i];
        const double from = shareBefore[i][(size_t)s] * levelBefore * level;
        const double step = (now.share[i][(size_t)s] * now.level * level - from) / kBlock;
        for (int n = 0; n < kBlock; n++) feed[i % kLines][n] += (from + step * (n + 1)) * x[(size_t)n];
    }

    // rows -> lines, for all channels together
    for (int step = 1; step < kLines; step *= 2)
        for (int k = 0; k < kLines; k++) {
            if (k & step) continue;
            double *p = feed[k], *q = feed[k + step];
            for (int n = 0; n < kBlock; n++) {
                const double sum = p[n] + q[n], difference = p[n] - q[n];
                p[n] = sum;
                q[n] = difference;
            }
        }

    // the loop filters: two lines at once
    for (int k = 0; k < kLines; k += 2) {
        Pair b0[kStages], b1[kStages], b2[kStages], a1[kStages], a2[kStages], z0[kStages], z1[kStages];
        for (int st = 0; st < kStages; st++) {
            const auto& c = filter[b][st];
            b0[st] = Pair::load(c[0] + k);
            b1[st] = Pair::load(c[1] + k);
            b2[st] = Pair::load(c[2] + k);
            a1[st] = Pair::load(c[3] + k);
            a2[st] = Pair::load(c[4] + k);
            z0[st] = Pair::load(filterState[s][st][0] + k);
            z1[st] = Pair::load(filterState[s][st][1] + k);
        }
        const Pair gain = Pair::load(set.gain + k);
        for (int n = 0; n < kBlock; n++) {
            Pair x = Pair::of(run[k][n], run[k + 1][n]);
            for (int st = 0; st < kStages; st++) {
                const Pair y = b0[st] * x + z0[st];
                z0[st] = b1[st] * x - a1[st] * y + z1[st];
                z1[st] = b2[st] * x - a2[st] * y;
                x = y;
            }
            x = x * gain;
            run[k][n] = x.first();
            run[k + 1][n] = x.second();
        }
        for (int st = 0; st < kStages; st++) {
            z0[st].store(filterState[s][st][0] + k);
            z1[st].store(filterState[s][st][1] + k);
        }
    }

    // M = spread I + mix S, S = skew-symmetric conference matrix of order 8 / sqrt(7): lossless for every Density
    static constexpr signed char kMatrix[kLines][kLines] = {
        { 0, 1, 1, 1, 1, 1, 1, 1 },     { -1, 0, 1, 1, -1, 1, -1, -1 }, { -1, -1, 0, 1, 1, -1, 1, -1 },
        { -1, -1, -1, 0, 1, 1, -1, 1 }, { -1, 1, -1, -1, 0, 1, 1, -1 }, { -1, -1, 1, -1, -1, 0, 1, 1 },
        { -1, 1, -1, 1, -1, -1, 0, 1 }, { -1, 1, 1, -1, 1, -1, -1, 0 },
    };
    const double turn = now.mix * 0.377964473;
    sound[s].fill(0.0);
    for (int k = 0; k < kLines; k++) {
        double* to = lines.write(s * kLines + k);
        double c[kLines];
        for (int j = 0; j < kLines; j++) c[j] = j == k ? now.spread : turn * kMatrix[k][j];
        for (int n = 0; n < kBlock; n++)
            to[n] = feed[k][n] + c[0] * run[0][n] + c[1] * run[1][n] + c[2] * run[2][n] + c[3] * run[3][n] + c[4] * run[4][n] +
                    c[5] * run[5][n] + c[6] * run[6][n] + c[7] * run[7][n];
        const double sign = k % 2 ? -1.0 : 1.0;
        for (int n = 0; n < kBlock; n++) sound[s][(size_t)n] += sign * run[k][n];
    }
}

void ChannelTails::block(const RingBank& input) {
    std::copy_n(now.share, kMax, shareBefore);
    levelBefore = now.level;
    if (moving) glide();
    if (fade > 0) fadeGains();
    // every line wanders a little around its length (a new aim every 0.15 to 0.4 s), so that no resonance stands still
    for (auto& bank : drifts)
        for (Drift& d : bank) {
            if ((d.left -= kBlock) <= 0) {
                d.target = 2.0 * random();
                d.left = (int)((0.15 + 0.25 * random()) * srate);
            }
            d.before = d.value;
            d.smooth += (d.target - d.smooth) * driftCoef;
            d.value += (d.smooth - d.value) * driftCoef;
        }
    feed(input);
    for (int s = 0; s < count; s++) network(s);
    lines.advance(kBlock);
    allpasses.advance(kBlock);
    for (int b = 0; b < 2; b++) std::copy_n(now.lines[b].length, kLines, lengthBefore[b]);
    fade = std::max(0.0, fade - kBlock * fadeStep);
}

void ChannelTails::process(const RingBank& input, Sound& out) {
    if (played >= kBlock) {
        block(input);
        played = 0;
    }
    for (int s = 0; s < count; s++) out.tail[(size_t)s] = sound[s][(size_t)played];
    played++;
}

}   // namespace channels

// ---------------------------------------------------------------- all together

void ChannelRoom::prepare(double sampleRate, int channelCount) {
    if (sampleRate == srate && channelCount == count) return;
    srate = sampleRate;
    count = channelCount;
    input.allocate(count, (int)std::ceil(srate * 2.2) + 32);
    delay.allocate(count, srate);
    taps.allocate(count, srate);
    tails.allocate(count, srate);
}
void ChannelRoom::clear() {
    input.clear();
    delay.clear();
    taps.clear();
    tails.clear();
}
void ChannelRoom::setScene(const channels::Scene& s) {
    delay.setScene(s.echo, s.srate);
    taps.setScene(s);
    tails.setScene(s);
}

const channels::PerChannel& ChannelRoom::echoes(const channels::PerChannel& x, const channels::PerChannel& send,
                                                const channels::EchoNow* echo) {
    heard = x;
    if (echo) delay.process(send, *echo, heard);
    return heard;
}

const channels::Sound& ChannelRoom::room(bool on, bool off) {
    for (int i = 0; i < count; i++) input.now(i) = heard[(size_t)i];
    sound = {};
    if (on) {
        taps.process(input, sound);
        tails.process(input, sound);
    }
    if (off) taps.roomOff(input, sound);
    input.advance();
    return sound;
}

}   // namespace ahh
