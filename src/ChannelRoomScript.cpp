// CHANNELS, the side of the script: hands the geometry and the settings of a block to the ChannelRoom and runs it sample by
// sample (the built-in functions ahh_chblock, ahh_chin, ahh_chroom and ahh_chclear of jsfx/Ahh.jsfx).
#include "gen.h"
#include <algorithm>

namespace ahh {
namespace {

using namespace channels;

inline double* at(double* mem, double base) { return mem + (int64_t)(base + 0.00001); }   // a script array (alloc address)

// one set of reverb lines as the script designed it: lengths, allpasses, octave filters, gains
void readLines(Lines& to, const double* length, const double* filter, const double* gain, const double* allpass,
               const double* share) {
    std::copy_n(length, kLines, to.length);
    std::copy_n(gain, kLines, to.gain);
    std::copy_n(share, kLines, to.allpassShare);
    for (int k = 0; k < kLines; k++) {
        to.allpass[0][k] = rt_i32(allpass[k]);
        to.allpass[1][k] = rt_i32(allpass[kLines + k]);
        std::copy_n(filter + k * kStages * 5, kStages * 5, to.filter[k]);
    }
}

// The source model's filter for the repeats as one chain of biquads (the script's dvlin): high-pass, EQ bands, low-pass; the
// first-order parts are biquads with two zero coefficients.
int readDevice(double (&to)[kDevice][5], const double* fzb, int highpass, bool highpassFirst, int bands, int lowpass,
               bool lowpassFirst) {
    int n = 0;
    const auto add = [&](const double* c, int count) {
        for (int i = 0; i < count && n < kDevice; i++, n++) std::copy_n(c + i * 5, 5, to[n]);
    };
    const auto addFirst = [&](const double* c) {
        const double biquad[5] = { c[0], c[1], 0.0, c[2], 0.0 };
        add(biquad, 1);
    };
    add(fzb, highpass);
    if (highpassFirst) addFirst(fzb + 64);
    add(fzb + 48, bands);
    add(fzb + 24, lowpass);
    if (lowpassFirst) addFirst(fzb + 68);
    return n;
}

}   // namespace

double Gen::ahh_chblock(double snap) {
    double* m = mem.p;
    channelRoom.prepare(v_srate, kMax - 1);
    Scene& s = channelScene;
    s.count = std::min(rt_i32(g_qns), kMax - 1);
    s.srate = v_srate;
    s.frames = std::max(1, rt_i32(v_samplesblock));
    s.snap = B(snap);
    s.motion = B(g_mtrun);
    const int row = rt_i32(g_qspk);
    for (int i = 0; i < s.count; i++) {
        for (int t = 0; t < kTaps; t++) {
            const int from = i * 8 + t;
            Tap& tap = s.taps[i][(size_t)t];
            tap.delay = at(m, g_cnl)[from] + g_dopa;   // (with the extra Doppler of the one source)
            tap.lowpass = at(m, g_cna)[from];
            tap.lowpassMix = at(m, g_cnm)[from];
            std::copy_n(at(m, g_cng) + from * row, s.count, tap.gain.begin());
        }
        std::copy_n(at(m, g_cnw) + i * row, s.count, s.tail.share[i].begin());
    }

    TailScene& t = s.tail;
    t.preDelay = g_xld;
    t.level = g_xlg;
    t.rearLevel = g_qtailr;
    t.rearDelay = std::max(1, rt_i32(g_qrd));
    for (int i = 0; i < s.count; i++) t.rear[i] = i > 2 && B(at(m, g_qtw)[i]);
    readLines(t.lines[0], at(m, g_flen), at(m, g_fqc), at(m, g_fqg), at(m, g_lapl), at(m, g_lapk));
    readLines(t.lines[1], at(m, g_flenb), at(m, g_fqcb), at(m, g_fqgb), at(m, g_lapl) + 16, at(m, g_lapk) + 8);
    t.spread = g_xth;
    t.mix = g_xsh;
    t.lineAllpass = 0.6875 * g_xden;   // (as in the script)
    t.diffuser = 0.72 * g_xden;
    for (int a = 0; a < 4; a++) t.diffuserLength[a] = std::max(1, rt_i32(at(m, g_aplen)[a]));
    t.lowpass = g_xllp;
    t.lowpassMix = g_xlm;
    t.boundary = g_xbng;
    t.boundaryCoef = g_xbna;
    t.bodyLowCoef = g_dircb;
    t.bodyLowGain = g_dirbg;
    t.bodyHighCoef = g_dirc;
    t.bodyHighGain = g_dirshg;
    t.drift = g_moddep;

    EchoScene& e = s.echo;
    e.lines = std::min(rt_i32(g_cnen), kMax);
    for (int p = 0; p < kMax; p++) {
        e.speaker[p] = rt_i32(at(m, g_cnes)[p]);
        e.next[p] = rt_i32(at(m, g_cnex)[p]);
        e.entry[p] = rt_i32(at(m, g_cnei)[p]);
        e.right[p] = B(at(m, g_cner)[p]);
    }
    e.travel = g_xtrv > 0;
    e.pingPong = !e.travel && B(g_dlpp);
    std::copy_n(at(m, g_dlc), 10, e.filter[0]);
    std::copy_n(at(m, g_dlc) + 10, 10, e.filter[1]);
    e.type = rt_i32(g_xdty);
    e.typeCoef = g_dtya;
    e.typeHold = std::max(1, rt_i32(g_dtyh));
    e.deviceStages = !B(g_xddv) ? 0
                                : readDevice(e.device, at(m, g_fzb), rt_i32(g_fzhpb), B(g_fzhpo), rt_i32(g_fznp),
                                             rt_i32(g_fzlpb), B(g_fzlpo));
    e.devicePeak = g_dvpk;
    channelRoom.setScene(s);
    return 0.0;
}

double Gen::ahh_chin(double) {
    double* m = mem.p;
    const int n = channelScene.count;
    PerChannel x {}, send {};
    std::copy_n(at(m, g_cnx), n, x.begin());
    std::copy_n(at(m, g_cnsd), n, send.begin());
    EchoNow now;
    const bool delayRuns = g_cdon > 0.00001 || g_dlhold > 0;
    if (delayRuns) {
        const double level = g_cdon * g_cdmx * (g_xduk > 0.001 || g_cduk < 0.999999 ? g_cduk : 1.0);
        now.send = g_cdon * g_cdin;
        now.drive = g_cddr;
        now.time[0] = g_cdtl + g_dml;
        now.time[1] = g_cdtr + g_dmr;
        now.feedback[0] = g_cdfl;
        now.feedback[1] = g_cdfr;
        now.level[0] = g_cdgl * g_cdml * level;
        now.level[1] = g_cdgr * g_cdmr * level;
    }
    const PerChannel& heard = channelRoom.echoes(x, send, delayRuns ? &now : nullptr);
    // All channels as one signal, for the later reflections they share: the downmix of the one source, 3 dB louder - C at its
    // full level, as in its own direct sound.
    double sides = 0;
    for (int i = 3; i < n; i++) sides += heard[(size_t)i];
    g_cnmx = heard[2] + 0.70710678 * (heard[0] + heard[1]) + 0.5 * sides;
    return 0.0;
}

// share: how much of the sound is the room's (1 = room on, 0 = off, between them during the fade)
double Gen::ahh_chroom(double share) {
    double* m = mem.p;
    const Sound& s = channelRoom.room(share > 0.0, share < 1.0);
    std::copy_n(s.direct.begin(), kMax, at(m, g_cnd));
    std::copy_n(s.early.begin(), kMax, at(m, g_cne));
    std::copy_n(s.tail.begin(), kMax, at(m, g_cnu));
    std::copy_n(s.off.begin(), kMax, at(m, g_cno));
    g_cnlf = s.lfe;
    g_cnlo = s.lfeOff;
    return 0.0;
}

double Gen::ahh_chclear(double) {
    channelRoom.clear();
    return 0.0;
}

}   // namespace ahh
