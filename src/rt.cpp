// The runtime's library functions: see rt.h. Each one behaves as the function of the same name in REAPER's JSFX.
#include "rt.h"
#include "meta.h"
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <algorithm>
#include <cctype>
extern "C" {
#include "fft.h"
}

#if defined(_MSC_VER)
#define AHH_NOINLINE __declspec(noinline)
#else
#define AHH_NOINLINE __attribute__((noinline))
#endif

namespace ahh {

// ---- libm wrappers: separate TU, never inlined, never constant-folded by the compiler ----
AHH_NOINLINE double rt_sin(double x) { return ::sin(x); }
AHH_NOINLINE double rt_cos(double x) { return ::cos(x); }
AHH_NOINLINE double rt_tan(double x) { return ::tan(x); }
AHH_NOINLINE double rt_exp(double x) { return ::exp(x); }
AHH_NOINLINE double rt_log(double x) { return ::log(x); }
AHH_NOINLINE double rt_log10(double x) { return ::log10(x); }
AHH_NOINLINE double rt_pow(double a, double b) { return ::pow(a, b); }
AHH_NOINLINE double rt_atan2(double a, double b) { return ::atan2(a, b); }

static bool g_fftInit = false;

// (calloc: zero pages the system backs with RAM only when they are written)
Mem::Mem() { p = (double*)std::calloc((size_t)MEMSIZE, sizeof(double)); }
Mem::~Mem() { std::free(p); }

Runtime::Runtime() {
    memSlots = mem.ok() ? (uint64_t)MEMSIZE : 0;
    memLimit = (double)memSlots;
    if (!g_fftInit) {
        WDL_fft_init();
        g_fftInit = true;
    }
}

// ---------------- memory (nseel-ram.c semantics) ----------------
// The delay reads themselves are in delay.cpp; here the script's numbers become a buffer (false: not a usable one).
bool Runtime::delayLine(DelayLine& l, double buf, double len, double w) {
    const int64_t base = (int64_t)(buf + 0.00001), n = (int64_t)(len + 0.00001);
    if (!mem.ok() || base < 0 || n < 32 || base + n > (int64_t)MEMSIZE) return false;
    l = { mem.p + base, n, w };
    return true;
}
double Runtime::dlyread(double buf, double len, double w, double d) {
    DelayLine l;
    return delayLine(l, buf, len, w) ? delayRead(l, d, false) : 0.0;
}
double Runtime::dlyreadhq(double buf, double len, double w, double d) {
    DelayLine l;
    return delayLine(l, buf, len, w) ? delayRead(l, d, true) : 0.0;
}
// dlyreadn(out, count, buf, step, len, w, d): count lines of the same length, line i at buf + i * step, read d[i] samples
// before w into out[i]
double Runtime::dlyreadn(double outv, double countv, double buf, double step, double len, double w, double dv) {
    const int64_t out = (int64_t)(outv + 0.00001), d = (int64_t)(dv + 0.00001);
    const int count = rt_i32(countv);
    if (!mem.ok() || count < 1 || out < 0 || d < 0 || out + count > MEMSIZE || d + count > MEMSIZE) return 0.0;
    DelayReader reader;
    for (int i = 0; i < count; i++) {
        DelayLine l;
        if (delayLine(l, buf + i * step, len, w)) reader.read(l, mem.p[d + i], false, mem.p + out + i);
        else mem.p[out + i] = 0.0;
    }
    reader.finish();
    return 0.0;
}

// bqrun(x, cb, st, n): x through n cascaded biquads (5 coefficients each at cb, 2 states each at st, transposed direct
// form II). The same arithmetic, in the same order, as the script function it replaces (states flushed like any EEL store).
double Runtime::bqrun(double x, double cbv, double stv, double nv) {
    const int64_t cb = (int64_t)(cbv + 0.00001), st = (int64_t)(stv + 0.00001);
    int n = rt_i32(nv);
    if (n < 1) return x;
    if (!mem.ok() || cb < 0 || st < 0 || n > 64 || cb + 5 * (int64_t)n > (int64_t)MEMSIZE ||
        st + 2 * (int64_t)n > (int64_t)MEMSIZE)
        return x;
    const double* c = mem.p + cb;
    double* z = mem.p + st;
    for (int i = 0; i < n; i++, c += 5, z += 2) {
        const double y = c[0] * x + z[0];
        z[0] = dnf(c[1] * x - c[3] * y + z[1]);
        z[1] = dnf(c[2] * x - c[4] * y);
        x = y;
    }
    return x;
}

// bqbank(x, count, cb, cstep, st, sstep, n): count signals x[0] ... in place, each through its own n cascaded biquads - signal i
// uses the coefficients at cb + i * cstep (cstep 0: all the same) and the states at st + i * sstep. The same as count
// calls of bqrun, two signals at a time.
// Rationale (2026-12-23, performance): the loop filters of the reverb (8 lines x 6 biquads, twice in surround) and the bass
// steering (every loudspeaker) are the filters that run on every sample.
double Runtime::bqbank(double xv, double countv, double cbv, double cstepv, double stv, double sstepv, double nv) {
    const int64_t xo = (int64_t)(xv + 0.00001), cb = (int64_t)(cbv + 0.00001), st = (int64_t)(stv + 0.00001);
    const int64_t cstep = (int64_t)(cstepv + 0.00001), sstep = (int64_t)(sstepv + 0.00001);
    const int count = rt_i32(countv), n = rt_i32(nv);
    if (n < 1 || n > 64 || count < 1 || count > 64) return 0.0;
    if (!mem.ok() || xo < 0 || cb < 0 || st < 0 || cstep < 0 || sstep < 0 || xo + count > MEMSIZE ||
        cb + count * cstep + 5 * (int64_t)n > MEMSIZE || st + count * sstep + 2 * (int64_t)n > MEMSIZE)
        return 0.0;
    double* xs = mem.p + xo;
    int i = 0;
    for (; i + 1 < count; i += 2) {
        const double *c = mem.p + cb + i * cstep, *d = c + cstep;
        double *z = mem.p + st + i * sstep, *y = z + sstep;
        Pair x = Pair::load(xs + i);
        for (int k = 0; k < n; k++, c += 5, d += 5, z += 2, y += 2) {
            const Pair c01 = Pair::load(c), d01 = Pair::load(d), c23 = Pair::load(c + 2), d23 = Pair::load(d + 2);
            const Pair zz = Pair::load(z), yy = Pair::load(y);
            const Pair out = Pair::firsts(c01, d01) * x + Pair::firsts(zz, yy);
            const Pair z0 = Pair::flushed(Pair::seconds(c01, d01) * x - Pair::seconds(c23, d23) * out + Pair::seconds(zz, yy));
            const Pair z1 = Pair::flushed(Pair::firsts(c23, d23) * x - Pair::of(c[4], d[4]) * out);
            Pair::firsts(z0, z1).store(z);
            Pair::seconds(z0, z1).store(y);
            x = out;
        }
        Pair::flushed(x).store(xs + i);
    }
    if (i < count) ASG(xs[i], bqrun(xs[i], cbv + (double)(i * cstep), stv + (double)(i * sstep), nv));
    return 0.0;
}

// memset(dest, value, length): clipped to the memory, never an error
double Runtime::memset(double dest, double v, double lenv) {
    int offs = (int)(dest + 0.0001), len = (int)(lenv + 0.0001);
    if (offs < 0) {
        len += offs;
        offs = 0;
    }
    if (!mem.ok() || offs >= MEMSIZE) return dest;
    if (offs + (int64_t)len > MEMSIZE) len = (int)(MEMSIZE - offs);
    if (len < 1) return dest;
    std::fill(mem.begin() + offs, mem.begin() + offs + len, v);
    return dest;
}
// memcpy(dest, src, length): the ranges may overlap
double Runtime::memcpy(double dest, double src, double lenv) {
    int d = (int)(dest + 0.0001), s = (int)(src + 0.0001), len = (int)(lenv + 0.0001);
    if (s < 0) {
        len += s;
        d -= s;
        s = 0;
    }
    if (d < 0) {
        len += d;
        s -= d;
        d = 0;
    }
    if (!mem.ok()) return dest;
    if (s + (int64_t)len > MEMSIZE) len = (int)(MEMSIZE - s);
    if (d + (int64_t)len > MEMSIZE) len = (int)(MEMSIZE - d);
    if (s == d || len < 1) return dest;
    std::memmove(&mem[d], &mem[s], sizeof(double) * (size_t)len);
    return dest;
}
// the FFT size as a power of two (16 ... 32768 points; fewer than the minimum: no transform)
static int fftBits(double lenv, int minbits) {
    int l = (int)(lenv + 0.0001), bitl = 0;
    while (l > 1 && bitl < 15) {
        bitl++;
        l >>= 1;
    }
    return bitl < minbits ? -1 : bitl;
}
// fft / ifft / fft_permute / fft_ipermute on complex pairs in the script's memory (WDL's FFT, as REAPER uses it).
// dir: 0 forward, 1 inverse, 4 / 5 reorder the bins to and from ascending frequency
static double doFFT(Runtime& r, double start, double lenv, int dir) {
    const int offs = (int)(start + 0.0001);
    const int bitl = fftBits(lenv, (dir & 4) ? 3 : 4);
    if (bitl < 0) return start;
    const int ilen = 1 << bitl;
    const int shift = (dir & 2) ? 0 : 1;
    if (offs < 0 || offs / 65536 != (offs + (ilen << shift) - 1) / 65536) return start;
    if (!r.mem.ok() || offs + (ilen << shift) > MEMSIZE) return start;
    double* data = &r.mem[offs];
    if (dir == 4 || dir == 5) {
        std::vector<double> tmp(data, data + ilen * 2);
        for (int x = 0; x < ilen * 2; x += 2) {
            const int y = WDL_fft_permute(ilen, x / 2) * 2;
            if (dir == 4) {
                data[x] = tmp[y];
                data[x + 1] = tmp[y + 1];
            } else {
                data[y] = tmp[x];
                data[y + 1] = tmp[x + 1];
            }
        }
    } else if (dir == 0 || dir == 1) {
        WDL_fft((WDL_FFT_COMPLEX*)data, ilen, dir & 1);
    }
    return start;
}
double Runtime::fft(double s, double l) { return doFFT(*this, s, l, 0); }
double Runtime::ifft(double s, double l) { return doFFT(*this, s, l, 1); }
double Runtime::fft_permute(double s, double l) { return doFFT(*this, s, l, 4); }
double Runtime::fft_ipermute(double s, double l) { return doFFT(*this, s, l, 5); }

// ---------------- strings ----------------
// (eel_strings.h semantics; ids: 0..1023 user, 10000 literals, 90000 named, 190000 unnamed)
// the string with this number (null: no such string, or a literal asked for writing)
Runtime::Str* Runtime::str(double id, bool forWrite) {
    const int idx = (int)(id + 0.5);
    auto it = strs.find(idx);
    if (it == strs.end()) {
        if (idx >= 0 && idx < 1024) {
            auto& s = strs[idx];
            return &s;
        }
        return nullptr;
    }
    if (forWrite && it->second.ro) return nullptr;
    return &it->second;
}
const std::string& Runtime::cstr(double id) {
    static const std::string empty;
    Str* s = str(id, false);
    return s ? s->s : empty;
}
double Runtime::strcpy(double d, double s) {
    Str* w = str(d, true);
    if (!w) return d;
    std::string v = cstr(s);
    w->s = v;
    return d;
}
double Runtime::strcat(double d, double s) {
    Str* w = str(d, true);
    if (!w) return d;
    std::string v = cstr(s);
    w->s += v;
    return d;
}
double Runtime::strcmp(double a, double b) {
    const int c = cstr(a).compare(cstr(b));
    return c < 0 ? -1.0 : (c > 0 ? 1.0 : 0.0);
}
double Runtime::strlen(double s) { return (double)cstr(s).size(); }
double Runtime::str_setlen(double s, double lenv) {
    Str* w = str(s, true);
    if (!w) return s;
    int l = (int)lenv;
    if (l < 0) l = 0;
    w->s.resize((size_t)l, ' ');
    return s;
}
// str_getchar(str, index): the byte at index (a negative index counts from the end), 0 outside
double Runtime::str_getchar(std::initializer_list<double> a) {
    const double* p = a.begin();
    const std::string& s = cstr(p[0]);
    const double idx = p[1];
    int l = (int)idx;
    const int wl = (int)s.size();
    if (idx < 0.0) l += wl;
    if (l >= 0 && l < wl) return (double)(unsigned char)s[(size_t)l];
    return 0.0;
}
// sprintf's formatting: %d %x %f %g %e %c %s (the string with that number) with flags, width and precision; every
// argument is a script number
std::string Runtime::format(const std::string& fmt, const double* args, int nargs) {
    std::string out;
    int ap = 0;
    size_t i = 0;
    while (i < fmt.size()) {
        if (fmt[i] == '%' && i + 1 < fmt.size() && fmt[i + 1] == '%') {
            out += '%';
            i += 2;
            continue;
        }
        if (fmt[i] != '%') {
            out += fmt[i++];
            continue;
        }
        size_t j = i + 1;
        while (j < fmt.size() && std::strchr("-+ #0", fmt[j])) j++;
        while (j < fmt.size() && (std::isdigit((unsigned char)fmt[j]) || fmt[j] == '.')) j++;
        while (j < fmt.size() && std::strchr("lhLqjzt", fmt[j])) j++;
        if (j >= fmt.size()) break;
        const char ct = fmt[j];
        std::string fs = fmt.substr(i, j - i);
        fs.erase(std::remove_if(fs.begin() + 1, fs.end(), [](char c) { return std::strchr("lhLqjzt", c) != nullptr; }),
                 fs.end());
        const double v = ap < nargs ? args[ap] : 0.0;
        ap++;
        char buf[512];
        if (ct == 's' || ct == 'S') {
            if (fs == "%") out += cstr(v);
            else {
                std::snprintf(buf, sizeof buf, (fs + "s").c_str(), cstr(v).c_str());
                out += buf;
            }
        } else if (std::strchr("xXdui", ct)) {
            std::snprintf(buf, sizeof buf, (fs + ct).c_str(), (int)v);
            out += buf;
        } else if (ct == 'c') {
            out += (char)(int)v;
        } else if (std::strchr("eEfFgG", ct)) {
            std::snprintf(buf, sizeof buf, (fs + ct).c_str(), v);
            out += buf;
        } else break;
        i = j + 1;
    }
    return out;
}
double Runtime::sprintf(std::initializer_list<double> a) {
    const double* p = a.begin();
    const double d = p[0];
    std::string res = format(cstr(p[1]), p + 2, (int)a.size() - 2);
    Str* w = str(d, true);
    if (w) w->s = res;
    return d;
}

// ---------------- @serialize ----------------
// The state "file" (handle 0): in write mode file_var appends a value, in read mode it takes the next one (0 and a
// return of 0 at the end - an older state simply has fewer values). file_avail tells the script which mode it is in.
double Runtime::file_avail(double h) {
    if ((int)std::lround(h) != 0) return 0.0;
    return serMode == 1 ? -1.0 : 0.0;
}
double Runtime::file_var(double h, double& v) {
    if ((int)std::lround(h) != 0) return 0.0;
    if (serMode == 1) {
        serBuf.push_back((float)v);
        return 1.0;
    }
    if (serMode == 0) {
        if (serPos >= serBuf.size()) {
            v = 0;
            return 0.0;
        }
        v = (double)serBuf[serPos++];
        return 1.0;
    }
    return 0.0;
}
// file_mem(handle, address, length): a block of memory, value by value
double Runtime::file_mem(double h, double offv, double lenv) {
    const int off = (int)std::lround(offv), len = (int)std::lround(lenv);
    if ((int)std::lround(h) != 0 || off < 0 || len <= 0) return 0.0;
    for (int i = 0; i < len; i++) {
        double& slot = M(off + i);
        double v = slot;
        if (!file_var(h, v)) return (double)i;
        if (serMode == 0) slot = v;
    }
    return (double)len;
}

// ---------------- sliders ----------------
// The declared default and range of slider n. kSliders follows the order of the script, not the numbers, so it is searched:
// this only runs when values are reset or checked, never per sample.
// Rationale (2026-12-23, code cleanup): the script kept the same numbers a second and a third time in its own lists; now the
// slider lines are the only place.
static const SliderInfo* sliderInfo(double n) {
    const int idx = rt_i32(n + 0.00001);
    for (int i = 0; i < kNumSliders; i++)
        if (kSliders[i].idx == idx) return &kSliders[i];
    return nullptr;
}
double Runtime::slider_def(double n) {
    const SliderInfo* s = sliderInfo(n);
    return s ? s->def : 0.0;
}
double Runtime::slider_min(double n) {
    const SliderInfo* s = sliderInfo(n);
    return s ? s->lo : 0.0;
}
double Runtime::slider_max(double n) {
    const SliderInfo* s = sliderInfo(n);
    return s ? s->hi : 0.0;
}

// slider_automate(slider[, done]): the script moved a slider - the host records it. Without the second argument a
// single change; with it the start (0) or the end (1) of a drag, so the host can bracket the gesture.
double Runtime::slider_automate_idx(std::initializer_list<double> a) {
    const double* p = a.begin();
    const int idx = (int)p[0];
    const int mode = a.size() > 1 ? (B(p[1]) ? 1 : 0) : -1;
    if (host) host->sliderAutomate(idx, mode);
    return 0.0;
}
double Runtime::slider_automate_mask(std::initializer_list<double> a) {
    const double* p = a.begin();
    const uint64_t m = (uint64_t)rt_i64(p[0]);
    const int mode = a.size() > 1 ? (B(p[1]) ? 1 : 0) : -1;
    for (int i = 0; i < 64; i++)
        if (m & (1ull << i))
            if (host) host->sliderAutomate(i + 1, mode);
    return 0.0;
}
double Runtime::sliderchange_idx(double i) {
    if (host) host->sliderChanged((int)i);
    return 0.0;
}
double Runtime::sliderchange_mask(double m) {
    if (!host) return 0.0;
    if (m < 0) {
        host->sliderChanged(-1);
        return 0.0;
    }
    const uint64_t b = (uint64_t)rt_i64(m);
    for (int i = 0; i < 64; i++)
        if (b & (1ull << i)) host->sliderChanged(i + 1);
    return 0.0;
}
// seconds, steadily counting (the script uses it for animations and timeouts)
double Runtime::time_precise() {
    if (fakeTime >= 0.0) return fakeTime;   // tests: a clock they set themselves (reproducible frames)
    using namespace std::chrono;
    return duration<double>(steady_clock::now().time_since_epoch()).count();
}

// ---------------- gfx (forward to the editor's backend) ----------------
#define ARGS                                                                                                                   \
    const double* p = a.begin();                                                                                               \
    const int n = (int)a.size();                                                                                               \
    (void)n
double Runtime::gfx_rect(std::initializer_list<double> a) {
    ARGS;
    if (gfx) gfx->rect(p[0], p[1], p[2], p[3], n > 4 ? B(p[4]) : true);
    return 0;
}
double Runtime::gfx_line(std::initializer_list<double> a) {
    ARGS;
    if (gfx) gfx->line(p[0], p[1], p[2], p[3], n > 4 ? B(p[4]) : true);
    return 0;
}
double Runtime::gfx_circle(std::initializer_list<double> a) {
    ARGS;
    if (gfx) gfx->circle(p[0], p[1], p[2], n > 3 ? B(p[3]) : false, n > 4 ? B(p[4]) : true);
    return 0;
}
double Runtime::gfx_arc(std::initializer_list<double> a) {
    ARGS;
    if (gfx) gfx->arc(p[0], p[1], p[2], p[3], p[4], n > 5 ? B(p[5]) : true);
    return 0;
}
double Runtime::gfx_triangle(std::initializer_list<double> a) {
    ARGS;
    if (gfx) gfx->triangle(p, n / 2);
    return 0;
}
double Runtime::gfx_roundrect(std::initializer_list<double> a) {
    ARGS;
    if (gfx) gfx->roundrect(p[0], p[1], p[2], p[3], p[4], n > 5 ? B(p[5]) : true);
    return 0;
}
double Runtime::gfx_ahhicon(std::initializer_list<double> a) {
    ARGS;
    if (gfx && n >= 3) gfx->ahhicon(p[0], p[1], p[2]);
    return 0;
}
double Runtime::gfx_gradrect(std::initializer_list<double> a) {
    ARGS;
    if (gfx) gfx->gradrect(p, n);
    return 0;
}
double Runtime::gfx_drawstr(std::initializer_list<double> a) {
    ARGS;
    if (gfx) gfx->drawstr(cstr(p[0]), n > 1 ? (int)p[1] : 0, n > 2 ? p[2] : 0, n > 3 ? p[3] : 0);
    return 0;
}
double Runtime::gfx_measurestr(double s, double& w, double& h) {
    if (gfx) gfx->measurestr(cstr(s), w, h);
    else {
        w = 0;
        h = 0;
    }
    return 0;
}
double Runtime::gfx_setfont(std::initializer_list<double> a) {
    ARGS;
    if (gfx) {
        if (n >= 3) {
            std::string face = cstr(p[1]);
            gfx->setfont((int)p[0], &face, p[2], n > 3 ? (int)p[3] : 0);
        } else gfx->setfont((int)p[0], nullptr, 0, 0);
    }
    return 1;
}
double Runtime::gfx_setimgdim(double img, double w, double h) {
    if (gfx) gfx->setimgdim((int)img, (int)w, (int)h);
    return 0;
}
double Runtime::gfx_blit(std::initializer_list<double> a) {
    ARGS;
    if (gfx) gfx->blit(p, n);
    return 0;
}
double Runtime::gfx_setcursor(std::initializer_list<double> a) {
    ARGS;
    if (gfx) gfx->setcursor((int)p[0]);
    return 0;
}
double Runtime::gfx_getchar(std::initializer_list<double> a) {
    ARGS;
    return gfx ? gfx->getchar(n > 0 ? p[0] : 0, n > 0) : 0;
}

}   // namespace ahh
