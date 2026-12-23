// Two doubles side by side, computed at once: a thin wrapper around the vector instructions every target of the plug-in
// has (SSE2 on Intel, NEON on Apple silicon), with a plain C++ version for anything else.
//
// Rationale (2026-12-23, performance): the hot loops do the same arithmetic for many independent signals (taps, reverb
// lines, loudspeakers). Two of them share one pass; every lane does exactly the operations of the scalar code in the same
// order, so the sound stays the same to the bit. Rejected: four lanes (AVX) - not every Mac and PC in the classroom has
// it - and letting one signal's sum run in several lanes, which rounds differently.
#pragma once
#include <cstdint>
#if defined(AHH_NO_SIMD)
// (tests: the plain C++ version on any machine)
#elif defined(__SSE2__) || defined(_M_X64)
#define AHH_SSE2 1
#include <emmintrin.h>
#elif defined(__aarch64__) || defined(_M_ARM64)
#define AHH_NEON 1
#include <arm_neon.h>
#endif

namespace ahh {

struct Pair {
#if defined(AHH_SSE2)
    __m128d v;
    static Pair load(const double* p) { return { _mm_loadu_pd(p) }; }
    static Pair of(double a, double b) { return { _mm_set_pd(b, a) }; }
    static Pair both(double a) { return { _mm_set1_pd(a) }; }
    void store(double* p) const { _mm_storeu_pd(p, v); }
    double first() const { return _mm_cvtsd_f64(v); }
    double second() const { return _mm_cvtsd_f64(_mm_unpackhi_pd(v, v)); }
    friend Pair operator+(Pair a, Pair b) { return { _mm_add_pd(a.v, b.v) }; }
    friend Pair operator-(Pair a, Pair b) { return { _mm_sub_pd(a.v, b.v) }; }
    friend Pair operator*(Pair a, Pair b) { return { _mm_mul_pd(a.v, b.v) }; }
    static Pair firsts(Pair a, Pair b) { return { _mm_unpacklo_pd(a.v, b.v) }; }
    static Pair seconds(Pair a, Pair b) { return { _mm_unpackhi_pd(a.v, b.v) }; }
    // rt.h's dnf() for both: 0 instead of a tiny value (below 2^-1021), an infinity or a NaN
    static Pair flushed(Pair a) {
        const __m128d mag = _mm_andnot_pd(_mm_set1_pd(-0.0), a.v);
        const __m128d ok = _mm_and_pd(_mm_cmpge_pd(mag, _mm_set1_pd(kTiny)), _mm_cmple_pd(mag, _mm_set1_pd(kHuge)));
        return { _mm_and_pd(a.v, ok) };
    }
#elif defined(AHH_NEON)
    float64x2_t v;
    static Pair load(const double* p) { return { vld1q_f64(p) }; }
    static Pair of(double a, double b) { return { vcombine_f64(vdup_n_f64(a), vdup_n_f64(b)) }; }
    static Pair both(double a) { return { vdupq_n_f64(a) }; }
    void store(double* p) const { vst1q_f64(p, v); }
    double first() const { return vgetq_lane_f64(v, 0); }
    double second() const { return vgetq_lane_f64(v, 1); }
    friend Pair operator+(Pair a, Pair b) { return { vaddq_f64(a.v, b.v) }; }
    friend Pair operator-(Pair a, Pair b) { return { vsubq_f64(a.v, b.v) }; }
    friend Pair operator*(Pair a, Pair b) { return { vmulq_f64(a.v, b.v) }; }
    static Pair firsts(Pair a, Pair b) { return { vzip1q_f64(a.v, b.v) }; }
    static Pair seconds(Pair a, Pair b) { return { vzip2q_f64(a.v, b.v) }; }
    static Pair flushed(Pair a) {
        const float64x2_t mag = vabsq_f64(a.v);
        const uint64x2_t ok = vandq_u64(vcgeq_f64(mag, vdupq_n_f64(kTiny)), vcleq_f64(mag, vdupq_n_f64(kHuge)));
        return { vreinterpretq_f64_u64(vandq_u64(vreinterpretq_u64_f64(a.v), ok)) };
    }
#else
    double a, b;
    static Pair load(const double* p) { return { p[0], p[1] }; }
    static Pair of(double x, double y) { return { x, y }; }
    static Pair both(double x) { return { x, x }; }
    void store(double* p) const {
        p[0] = a;
        p[1] = b;
    }
    double first() const { return a; }
    double second() const { return b; }
    friend Pair operator+(Pair x, Pair y) { return { x.a + y.a, x.b + y.b }; }
    friend Pair operator-(Pair x, Pair y) { return { x.a - y.a, x.b - y.b }; }
    friend Pair operator*(Pair x, Pair y) { return { x.a * y.a, x.b * y.b }; }
    static Pair firsts(Pair x, Pair y) { return { x.a, y.a }; }
    static Pair seconds(Pair x, Pair y) { return { x.b, y.b }; }
    static double flushed1(double x) {
        const double mag = x < 0 ? -x : x;
        return mag >= kTiny && mag <= kHuge ? x : 0.0;
    }
    static Pair flushed(Pair x) { return { flushed1(x.a), flushed1(x.b) }; }
#endif
    static constexpr double kTiny = 4.450147717014403e-308;   // 2^-1021
    static constexpr double kHuge = 1.7976931348623157e308;   // the largest finite number
};

}   // namespace ahh
