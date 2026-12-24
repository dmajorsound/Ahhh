// Native kernels: hot loops of the script written by hand in C++, called from the script as built-in functions.
//
// Rationale (2026-11-30, 1.5.1, faster): native tap loops. ahh_stand.md: 9.1.6 with Motion about 87 % -> 42 % of one
// core in the test (1.5.1 / 1.5.2).
// Why: the generated code reaches every array element through M() (an index check and a double -> int conversion per
// access). In the tap loop that is ~20 array accesses per tap and sample, 49 taps - most of the plug-in's time.
// Here the arrays are plain pointers. The arithmetic is the generated code's, operation for operation and in the
// same order (also the denormal flush of the script's "=" on memory, ASG), so the output is the same to the bit -
// checked with the null tests (stereo) and the 5.1 cases against the script version.
//
// Rationale (2026-12-23, performance): one pass per job instead of one long pass per tap - glide, read, filter, sum. No tap
// depends on another one's result, so the numbers stay the same, and the delay reads can run two at a time (DelayReader).
// ahh_taps and ahh_xtaps share the reading and filtering (hearTaps).
#include "gen.h"
#include "simd.h"

namespace ahh {
namespace {

constexpr int kMaxTaps = 64;     // the script's TS: the room for taps in every tap array
constexpr int kMaxModes = 128;   // the room for modes in mdM, mdC0 ...

inline double* at(double* mem, double base) { return mem + (int64_t)(base + 0.00001); }   // a script array (alloc address)
inline int index(double x) { return (int)(x + 0.00001); }

// one set of taps: the arrays that say how each tap sounds (index = tap), and the filters' memories
struct TapSet {
    const double *delayL, *delayR, *gainL, *gainR;   // delay (samples) and gain at each ear
    const double *lowpass, *lowpassMix;              // wall and air: one-pole coefficient, share of the unfiltered sound
    double *stateL, *stateR;                         // the low-pass memories
    const double *shadowL, *shadowR;                 // head shadow of the first taps: one-pole coefficients
    double *shadowStateL, *shadowStateR;
    double* stateSpeaker;   // the low-pass memory of the loudspeaker path (surround)
};
// what the taps deliver for one sample (index = tap; only where on is set)
struct TapSound {
    bool on[kMaxTaps];
    double l[kMaxTaps], r[kMaxTaps], speaker[kMaxTaps];
};

// one-pole low-pass, then the unfiltered sound mixed back in by its share
inline double wall(double x, double& state, double coef, double mix) {
    ASG(state, x + (state - x) * coef);
    return state + (x - state) * mix;
}
inline double shadow(double x, double& state, double coef) {
    ASG(state, x + (state - x) * coef);
    return state;
}

// Reads every audible tap from the input delay and filters it. The first nItd taps have their own time and head shadow at
// each ear, the others sound the same at both. forSpeakers: also each tap once more without the ear cues.
// own: the taps that belong to the one source alone (Channels: every input channel has its own of these); they hear
// inputs[1], all others inputs[0].
void hearTaps(const TapSet& s, const DelayLine* inputs, const double* own, int n, int nItd, bool hqItd, bool forSpeakers,
              TapSound& out) {
    DelayReader reader;
    for (int t = 0; t < n; t++) {
        out.on[t] = (s.gainL[t] + s.gainR[t]) > 1e-07;
        if (!out.on[t]) continue;
        const bool itd = t < nItd;
        const DelayLine& input = inputs[B(own[t]) ? 1 : 0];
        reader.read(input, s.delayL[t], itd && hqItd, &out.l[t]);
        if (itd) reader.read(input, s.delayR[t], hqItd, &out.r[t]);
        if (forSpeakers) reader.read(input, (s.delayL[t] + s.delayR[t]) * 0.5, false, &out.speaker[t]);
    }
    reader.finish();
    for (int t = 0; t < n; t++) {
        if (!out.on[t]) continue;
        out.l[t] = wall(out.l[t], s.stateL[t], s.lowpass[t], s.lowpassMix[t]);
        if (t < nItd) {
            out.r[t] = wall(out.r[t], s.stateR[t], s.lowpass[t], s.lowpassMix[t]);
            out.l[t] = shadow(out.l[t], s.shadowStateL[t], s.shadowL[t]);
            out.r[t] = shadow(out.r[t], s.shadowStateR[t], s.shadowR[t]);
        } else out.r[t] = out.l[t];
        if (forSpeakers) out.speaker[t] = wall(out.speaker[t], s.stateSpeaker[t], s.lowpass[t], s.lowpassMix[t]);
    }
}

// a gain on its way to its target: at most the factor grow per sample louder, never past the target
inline void glideGain(double& gain, double target, double speed, double grow) {
    double next = gain + (target - gain) * speed;
    if (next > gain * grow + 1e-05) next = gain * grow + 1e-05;
    ASG(gain, rt_min(next, rt_max(target, gain)));
}

// the loudspeakers a tap plays on: their gains (index = loudspeaker) and the list of those that are not silent
struct TapSpeakers {
    const double *gains, *list;
    int count;
    void add(double* bus, double x) const {
        for (int i = 0; i < count; i++) {
            const int j = index(list[i]);
            bus[j] += x * gains[j];
        }
    }
    double power() const {
        double sum = 0.0;
        for (int i = 0; i < count; i++) sum += rt_sqr(gains[index(list[i])]);
        return sum;
    }
};

// TRUE PEAK: the wave between two samples, read at 1/4, 1/2 and 3/4 with a windowed sinc of 16 samples (Blackman). The place is
// between the 8th and the 9th newest sample.
constexpr int kPeakTaps = 16;
struct PeakFilter {
    double c[3][kPeakTaps];
    PeakFilter() {
        const double pi = 3.14159265358979323846;
        for (int f = 0; f < 3; f++) {
            double sum = 0;
            for (int i = 0; i < kPeakTaps; i++) {
                const double x = i - (kPeakTaps / 2 - 1) - (f + 1) * 0.25, w = x / (kPeakTaps / 2);
                c[f][i] = std::sin(pi * x) / (pi * x) * (0.42 + 0.5 * std::cos(pi * w) + 0.08 * std::cos(2 * pi * w));
                sum += c[f][i];
            }
            for (double& v : c[f]) v /= sum;
        }
    }
};
const PeakFilter peakFilter;

}   // namespace

// ahh_taps(wiD): the per-sample tap loop of @sample (jsfx/Ahh.jsfx, "TAPS" before the crossfade): every reflection
// tap reads the input delay at its time, through its wall / air filter and (first taps) the head shadow, onto the ears
// and - surround (pro_on) - onto its loudspeakers. Glides the taps' delays and gains while they move (tmov).
// Results in the globals ntDL / ntDR (direct), ntEL / ntER (reflections), ntSDL ... ntSER (the same for taps that are
// not crossfaded, tSt) and qLFm (the direct sound for the LFE); the loudspeaker sums go straight into qDR / qER / qSDR / qSER.
double Gen::ahh_taps(double wid) {
    double* m = mem.p;
    double *cdl = at(m, g_cdl), *cdr = at(m, g_cdr), *cgl = at(m, g_cgl), *cgr = at(m, g_cgr);
    double *ca = at(m, g_ca), *csm = at(m, g_csm), *chl = at(m, g_chl), *chr = at(m, g_chr);
    const double *xgl = at(m, g_xgl), *xgr = at(m, g_xgr);
    const double *tst = at(m, g_tst), *spli = at(m, g_spli), *spln = at(m, g_spln);
    double* qg5c = at(m, g_qg5c);
    const bool pro = B(g_pro_on);
    const int qspk = index(g_qspk);
    const int n = std::min(rt_i32(g_nt), kMaxTaps);
    int nItd = 0;   // the taps with their own time at each ear
    while (nItd < n && (double)nItd < g_itdn) nItd++;

    if (B(g_tmov)) {
        const bool ramp = B(g_mtrmp);
        const double *xdl = at(m, g_xdl), *xdr = at(m, g_xdr), *ddl = at(m, g_ddl), *ddr = at(m, g_ddr);
        const double* qg5x = at(m, g_qg5x);
        for (int t = 0; t < n; t++) {
            double speed;
            if (ramp) {   // motion: straight lines
                cdl[t] += ddl[t];
                cdr[t] += ddr[t];
                speed = g_smm;
            } else {
                cdl[t] += (xdl[t] - cdl[t]) * g_smd;
                cdr[t] += (xdr[t] - cdr[t]) * g_smd;
                speed = (xgl[t] + xgr[t]) > (cgl[t] + cgr[t]) ? g_smu : g_sm;
            }
            glideGain(cgl[t], xgl[t], speed, g_grk);
            glideGain(cgr[t], xgr[t], speed, g_grk);
            if (pro) {   // the loudspeaker gains of this tap glide like the ear gains (only those in its list, see SPLI)
                const double* list = spli + t * qspk;
                const int k = rt_i32(spln[t]);
                for (int i = 0; i < k; i++) {
                    const int j = t * qspk + index(list[i]);
                    glideGain(qg5c[j], qg5x[j], speed, g_grk);
                }
            }
        }
    }
    if (B(g_fmov)) {
        const double *fda = at(m, g_fda), *fdsm = at(m, g_fdsm);
        for (int t = 0; t < n; t++) {
            ca[t] += fda[t];
            csm[t] += fdsm[t];
        }
    }
    const double *xhl = at(m, g_xhl), *xhr = at(m, g_xhr);
    for (int t = 0; t < nItd; t++) {
        if (!((cgl[t] + cgr[t]) > 1e-07)) continue;
        chl[t] += (xhl[t] - chl[t]) * g_sm;
        chr[t] += (xhr[t] - chr[t]) * g_sm;
    }

    const TapSet taps = { cdl, cdr, cgl,           cgr,           ca,          csm, at(m, g_lpl), at(m, g_lpr),
                          chl, chr, at(m, g_hdsl), at(m, g_hdsr), at(m, g_qlp) };
    TapSound s;
    DelayLine inputs[2];
    if (!delayLine(inputs[0], g_ibuf, g_maxin, wid) || !delayLine(inputs[1], g_dbuf, g_maxin, wid)) return 0.0;
    hearTaps(taps, inputs, at(m, g_cnk), n, nItd, true, pro, s);

    // the sums: [0] taps that are crossfaded with the old set, [1] the ones that are not (tSt)
    double dirl[2] = {}, dirr[2] = {}, erl[2] = {}, err[2] = {};
    double* directBus[2] = { at(m, g_qdr), at(m, g_qsdr) };
    double* earlyBus[2] = { at(m, g_qer), at(m, g_qser) };
    for (int t = 0; t < n; t++) {
        if (!s.on[t]) continue;
        const int k = B(tst[t]) ? 1 : 0;
        (t == 0 ? dirl : erl)[k] += s.l[t] * cgl[t];
        (t == 0 ? dirr : err)[k] += s.r[t] * cgr[t];
        if (!pro) continue;
        const TapSpeakers sp = { qg5c + t * qspk, spli + t * qspk, rt_i32(spln[t]) };
        sp.add((t == 0 ? directBus : earlyBus)[k], s.speaker[t]);
        if (t == 0) ASG(g_qlfm, s.speaker[t] * rt_sqrt(sp.power()));
    }
    g_ntdl = dirl[0];
    g_ntdr = dirr[0];
    g_ntel = erl[0];
    g_nter = err[0];
    g_ntsdl = dirl[1];
    g_ntsdr = dirr[1];
    g_ntsel = erl[1];
    g_ntser = err[1];
    return 0.0;
}

// ahh_xtaps(wiD): during a scene crossfade the OLD tap set (frozen: oDL, oGL, oA ... qG5o) keeps playing - the same
// reads and filters as ahh_taps without gliding. Results in ntODL / ntODR (direct), ntOEL / ntOER (reflections);
// the loudspeaker sums go into qODR / qOER, qLFm is blended with the crossfade gains of the sample before (xgN / xgO).
double Gen::ahh_xtaps(double wid) {
    double* m = mem.p;
    const double *ogl = at(m, g_ogl), *ogr = at(m, g_ogr), *splo = at(m, g_splo), *splon = at(m, g_splon);
    const double* qg5o = at(m, g_qg5o);
    const bool pro = B(g_pro_on);
    const int qspk = index(g_qspk);
    const int n = std::min(rt_i32(g_nt), kMaxTaps);
    int nItd = 0;
    while (nItd < n && (double)nItd < g_itdn) nItd++;

    const TapSet taps = { at(m, g_odl),   at(m, g_odr),   ogl,           ogr,          at(m, g_oa),
                          at(m, g_osm),   at(m, g_olpl),  at(m, g_olpr), at(m, g_ohl), at(m, g_ohr),
                          at(m, g_ohdsl), at(m, g_ohdsr), at(m, g_qlpo) };
    TapSound s;
    DelayLine inputs[2];
    if (!delayLine(inputs[0], g_ibuf, g_maxin, wid) || !delayLine(inputs[1], g_dbuf, g_maxin, wid)) return 0.0;
    hearTaps(taps, inputs, at(m, g_cnk), n, nItd, false, pro, s);

    double dirl = 0, dirr = 0, erl = 0, err = 0;
    double *directBus = at(m, g_qodr), *earlyBus = at(m, g_qoer);
    for (int t = 0; t < n; t++) {
        if (!s.on[t]) continue;
        (t == 0 ? dirl : erl) += s.l[t] * ogl[t];
        (t == 0 ? dirr : err) += s.r[t] * ogr[t];
        if (!pro) continue;
        const TapSpeakers sp = { qg5o + t * qspk, splo + t * qspk, rt_i32(splon[t]) };
        sp.add(t == 0 ? directBus : earlyBus, s.speaker[t]);
        if (t == 0) ASG(g_qlfm, g_qlfm * g_xgn + s.speaker[t] * rt_sqrt(sp.power()) * g_xgo);
    }
    g_ntodl = dirl;
    g_ntodr = dirr;
    g_ntoel = erl;
    g_ntoer = err;
    return 0.0;
}

// ahh_modes(x): the sum of the room modes for the input x (@sample, "ROOM MODES"). Mode k is a resonator with 6 numbers at
// mdM + 6 k: feedback coefficients a1, a2 - gain - its last two outputs y1, y2 - the gain it glides to (while mdmov is set).
// While the decay is automated (mdcmov) the coefficients come from mdC0 / mdC1, which move by mdD0 / mdD1 per sample.
// Rationale (2026-12-23, performance): up to 128 modes per sample, the biggest loop left in the generated code.
double Gen::ahh_modes(double x) {
    double* m = mem.p;
    const int n = std::min(rt_i32(g_mdn), kMaxModes);
    const bool coefMove = B(g_mdcmov), gainMove = coefMove || B(g_mdmov);
    double *c0 = at(m, g_mdc0), *c1 = at(m, g_mdc1);
    const double *d0 = at(m, g_mdd0), *d1 = at(m, g_mdd1);
    if (coefMove) {
        for (int k = 0; k < n; k++) {
            c0[k] += d0[k];
            c1[k] += d1[k];
        }
    }
    double* p = at(m, g_mdm);
    if (gainMove)
        for (int k = 0; k < n; k++) p[6 * k + 2] += (p[6 * k + 5] - p[6 * k + 2]) * g_sm;

    double sum = 0.0;
    int k = 0;
    const Pair in = Pair::both(x);
    for (; k + 1 < n; k += 2, p += 12) {   // two modes at a time, added up one after the other
        const Pair a = Pair::load(p), b = Pair::load(p + 6);
        const Pair gainY1a = Pair::load(p + 2), gainY1b = Pair::load(p + 8);
        const Pair a1 = coefMove ? Pair::load(c0 + k) : Pair::firsts(a, b);
        const Pair a2 = coefMove ? Pair::load(c1 + k) : Pair::seconds(a, b);
        const Pair gain = Pair::firsts(gainY1a, gainY1b), y1 = Pair::seconds(gainY1a, gainY1b), y2 = Pair::of(p[4], p[10]);
        const Pair y = gain * in - a1 * y1 - a2 * y2;
        p[4] = y1.first();
        p[10] = y1.second();
        p[3] = y.first();
        p[9] = y.second();
        sum += p[3];
        sum += p[9];
    }
    if (k < n) {
        const double y = p[2] * x - (coefMove ? c0[k] : p[0]) * p[3] - (coefMove ? c1[k] : p[1]) * p[4];
        p[4] = p[3];
        p[3] = y;
        sum += y;
    }
    return sum;
}

// ahh_tpeak(n): the highest level of the output channels qO[0 ... n - 1], this sample's and the wave's between the samples (see
// PeakFilter) - the limiter's detector. Memory at TPR: 32 per channel (16 samples, written twice so that a stretch of 16 is
// always in one piece), the write position, and for how many samples the slow part still has to run.
// Rationale (2026-12-23, performance): the wave between the samples can be at most about 2.5 times as high as the samples around
// it. Below 0.35 it cannot reach the limiter's ceiling, so the interpolation only runs around louder samples.
double Gen::ahh_tpeak(double n) {
    double *ring = at(mem.p, g_tpr), *out = at(mem.p, g_qo);
    double &writePos = ring[16 * 32], &hot = ring[16 * 32 + 1];
    const int channels = std::min(rt_i32(n), 16), w = rt_i32(writePos) & (kPeakTaps - 1), oldest = (w + 1) & (kPeakTaps - 1);
    double peak = 0.0;
    for (int c = 0; c < channels; c++) {
        ring[32 * c + w] = ring[32 * c + w + kPeakTaps] = out[c];
        peak = std::max(peak, std::fabs(out[c]));
    }
    writePos = oldest;
    if (peak > 0.35) hot = kPeakTaps;
    if (hot <= 0) return peak;
    hot -= 1;
    for (int c = 0; c < channels; c++) {
        const double* x = ring + 32 * c + oldest;   // oldest sample first
        for (const auto& coef : peakFilter.c) {
            Pair sum = Pair::both(0.0);
            for (int i = 0; i < kPeakTaps; i += 2) sum = sum + Pair::load(coef + i) * Pair::load(x + i);
            peak = std::max(peak, std::fabs(sum.first() + sum.second()));
        }
    }
    return peak;
}

}   // namespace ahh
