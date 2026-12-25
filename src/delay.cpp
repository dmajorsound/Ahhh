// Fractional delay reads: see delay.h.
#include "delay.h"
#include <algorithm>
#include <cmath>

namespace ahh {
namespace {

constexpr int kPhases = 256;   // table rows per sample; between two rows the coefficients are interpolated

// The Kaiser-windowed sinc for every phase. Row p holds the TAPS coefficients of phase p / 256, then the TAPS differences
// to the next row, so a read finds everything it needs side by side.
template <int TAPS> struct SincTable {
    double rows[kPhases + 1][2 * TAPS];
    explicit SincTable(double beta) {
        const double norm = bessel0(beta);
        for (int p = 0; p <= kPhases; p++) {
            const double t = (double)p / kPhases;
            double sum = 0.0;
            for (int k = 0; k < TAPS; k++) {
                const double x = (k - (TAPS / 2 - 1)) - t;   // distance of tap k from the read point
                const double sn = std::fabs(x) < 1e-12 ? 1.0
                                                       : std::sin(3.14159265358979323846 * x) / (3.14159265358979323846 * x);
                const double r = x / (TAPS / 2.0), wv = r * r < 1.0 ? bessel0(beta * std::sqrt(1.0 - r * r)) / norm : 0.0;
                rows[p][k] = sn * wv;
                sum += rows[p][k];
            }
            for (int k = 0; k < TAPS; k++) rows[p][k] /= sum;   // DC exactly 1 at every fraction
        }
        for (int p = 0; p <= kPhases; p++)
            for (int k = 0; k < TAPS; k++) rows[p][TAPS + k] = p < kPhases ? rows[p + 1][k] - rows[p][k] : 0.0;
    }
    // the modified Bessel function I0 (the Kaiser window is made of it)
    static double bessel0(double x) {
        double s = 1.0, t = 1.0;
        for (int k = 1; k < 60; k++) {
            t *= (x / (2.0 * k)) * (x / (2.0 * k));
            s += t;
        }
        return s;
    }
};
const double* sinc8() {
    static const SincTable<8> t(5.0);
    return t.rows[0];
}
const double* sinc16() {
    static const SincTable<16> t(7.0);
    return t.rows[0];
}

// two sinc reads at once: products two samples at a time, each read summed in its own lane, first sample first
template <int TAPS> inline void sincPair(const double* xa, const double* ca, double fa, const double* xb, const double* cb,
                                         double fb, double* outa, double* outb) {
    const Pair f1 = Pair::both(fa), f2 = Pair::both(fb);
    Pair acc = Pair::both(0.0);
    for (int k = 0; k < TAPS; k += 2) {
        const Pair a = (Pair::load(ca + k) + Pair::load(ca + TAPS + k) * f1) * Pair::load(xa + k);
        const Pair b = (Pair::load(cb + k) + Pair::load(cb + TAPS + k) * f2) * Pair::load(xb + k);
        acc = acc + Pair::firsts(a, b);
        acc = acc + Pair::seconds(a, b);
    }
    *outa = acc.first();
    *outb = acc.second();
}
template <int TAPS> inline double sincOne(const double* x, const double* c, double f) {
    double acc = 0.0;
    for (int k = 0; k < TAPS; k++) acc += (c[k] + c[TAPS + k] * f) * x[k];
    return acc;
}

inline double hermite(const DelayLine& l, int64_t i0, double t) {
    const int64_t im = i0 > 0 ? i0 - 1 : l.n - 1;
    const int64_t i1 = i0 + 1 < l.n ? i0 + 1 : 0;
    const int64_t i2 = i1 + 1 < l.n ? i1 + 1 : 0;
    const double xm = l.b[im], x0 = l.b[i0], x1 = l.b[i1], x2 = l.b[i2];
    return x0 + t * (0.5 * (x1 - xm) + t * ((xm - 2.5 * x0 + 2 * x1 - 0.5 * x2) + t * (0.5 * (x2 - xm) + 1.5 * (x0 - x1))));
}

// the samples around the read point in one piece: straight from the buffer, or copied to tmp when they cross its end
template <int TAPS> inline const double* samples(const DelayLine& l, int64_t i0, double* tmp) {
    const int64_t from = i0 - (TAPS / 2 - 1);
    if (from >= 0 && from + TAPS <= l.n) return l.b + from;
    for (int k = 0; k < TAPS; k++) {
        int64_t i = from + k;
        if (i < 0) i += l.n;
        else if (i >= l.n) i -= l.n;
        tmp[k] = l.b[i];
    }
    return tmp;
}

}   // namespace

DelayReader::DelayReader() : table8(sinc8()), table16(sinc16()) {}

template <int TAPS>
inline void DelayReader::add(const double* table, const DelayLine& line, int64_t i0, double t, double* out, Job& waiting) {
    const double ph = t * kPhases;
    const int p = (int)ph;
    const double* row = table + (int64_t)p * 2 * TAPS;
    if (!waiting.out) {
        waiting = { samples<TAPS>(line, i0, TAPS == 8 ? wrap8 : wrap16), row, ph - p, out };
        return;
    }
    double tmp[TAPS];
    sincPair<TAPS>(waiting.x, waiting.row, waiting.f, samples<TAPS>(line, i0, tmp), row, ph - p, waiting.out, out);
    waiting.out = nullptr;
}

void DelayReader::read(const DelayLine& line, double d, bool hq, double* out) {
    const double n = (double)line.n;
    double rp = line.w - d;
    if (rp < 0) rp += n;
    if (!(rp >= 0 && rp < 2.0 * n)) {   // (also: not a number)
        *out = 0.0;
        return;
    }
    int64_t i0 = (int64_t)rp;
    const double t = rp - (double)i0;
    if (i0 >= line.n) i0 -= line.n;
    if (hq && d >= 9.0) add<16>(table16, line, i0, t, out, wait16);
    else if (d >= 5.0) add<8>(table8, line, i0, t, out, wait8);
    else *out = hermite(line, i0, t);
}

void DelayReader::finish() {
    if (wait8.out) *wait8.out = sincOne<8>(wait8.x, wait8.row, wait8.f);
    if (wait16.out) *wait16.out = sincOne<16>(wait16.x, wait16.row, wait16.f);
    wait8.out = wait16.out = nullptr;
}

double delayRead(const DelayLine& line, double d, bool hq) {
    double v;
    DelayReader r;
    r.read(line, d, hq, &v);
    r.finish();
    return v;
}

void delayReadBlock(const DelayLine& line, double delay, double delayEnd, double* out, int n) {
    constexpr int kTaps = 8, kMost = 32;
    if (!(delay > 0 && delay < line.n && delayEnd > 0 && delayEnd < line.n)) {   // (also: not a number)
        std::fill_n(out, n, 0.0);
        return;
    }
    if (std::fabs(delayEnd - delay) >= 1.0) delay = delayEnd;   // (no glide: a jump, the caller crossfades)
    double coef[kTaps + 1] = {}, step[kTaps + 1] = {};          // of the first sample and what is added from sample to sample
    const double first = line.w - delay, last = line.w - delayEnd;
    const int64_t from = (int64_t)std::floor(std::min(first, last));
    const auto add = [&](double at, double start, double slope) {
        const int64_t i = (int64_t)std::floor(at);
        const double ph = (at - (double)i) * kPhases;
        const int p = (int)ph, shift = (int)(i - from);   // (0 or 1: the two reads can stand on neighboring samples)
        const double* row = sinc8() + (int64_t)p * 2 * kTaps;
        for (int k = 0; k < kTaps; k++) {
            const double c = row[k] + row[kTaps + k] * (ph - p);
            coef[k + shift] += c * start;
            step[k + shift] += c * slope;
        }
    };
    const bool moves = first != last;
    add(first, 1.0, moves ? -1.0 / n : 0.0);
    if (moves) add(last, 0.0, 1.0 / n);

    double wrap[kMost + kTaps + 1];
    int64_t start = from - (kTaps / 2 - 1);
    if (start < 0) start += line.n;
    const double* x = line.b + start;
    if (start + n + kTaps + 1 > line.n) {
        for (int i = 0; i < n + kTaps + 1; i++) wrap[i] = line.b[(start + i) % line.n];
        x = wrap;
    }
    for (int i = 0; i < n; i++) out[i] = 0.0;
    for (int k = 0; k <= kTaps; k++) {
        const double c = coef[k], d = step[k];
        if (c == 0.0 && d == 0.0) continue;
        for (int i = 0; i < n; i++) out[i] += (c + d * i) * x[i + k];
    }
}

}   // namespace ahh
