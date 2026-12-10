// CPU LOAD of the engine (no GUI): ahhtools perf fmt seconds [sliders.txt]
//   fmt = 0 stereo, 1 5.1, 2 7.1, 3 5.1.2, 4 5.1.4, 5 7.1.2, 6 7.1.4, 7 9.1.4, 8 9.1.6
//   sliders.txt = lines "slider value" (as test/cases)
// Runs noise through the engine in blocks of 256 at 48 kHz and prints the time per block as % of real time:
// mean, 99th percentile and max. On the Linux test machine only - a DAW on a Mac measures differently, compare runs here.
#include <juce_core/juce_core.h>
#include "engine.h"
#include <algorithm>
#include <chrono>
#include <fstream>
int perf_main(int argc, char** argv) {
    if (argc < 3) {
        std::printf("usage: ahhtools perf fmt seconds [sliders.txt]\n");
        return 1;
    }
    const int fmt = atoi(argv[1]);
    static const int ch[9] = { 2, 6, 8, 8, 10, 10, 12, 14, 16 };
    const int nc = ch[fmt];
    const int BS = 256;
    if (fmt > 0) {
        static char b[8];
        snprintf(b, 8, "%d", fmt);
        setenv("AHH_TEST_HOSTFMT", b, 1);
    }
    ahh::Engine e;
    e.setSampleRate(48000);
    e.setBlockSize(BS);
    e.setSlider(136, fmt);
    if (argc > 3) {
        std::ifstream f(argv[3]);
        int n;
        double v;
        while (f >> n >> v) e.setSlider(n, v);
    }
    std::vector<double> L(BS), R(BS);
    std::vector<std::vector<double>> ob(16, std::vector<double>(BS));
    const double* in[2] = { L.data(), R.data() };
    double* out[16];
    for (int i = 0; i < 16; i++) out[i] = ob[(size_t)i].data();
    ahh::TimeInfo ti;
    unsigned seed = 1;
    std::vector<double> t;
    const int nb = (int)(atof(argv[2]) * 48000 / BS);
    for (int b = 0; b < nb + 50; b++) {
        for (int i = 0; i < BS; i++) {
            seed = seed * 1664525u + 1013904223u;
            L[(size_t)i] = R[(size_t)i] = ((seed >> 8) / 8388608.0 - 1.0) * 0.3;
        }
        ti.position = b * BS / 48000.0;
        const auto a = std::chrono::steady_clock::now();
        e.process(in, out, 2, nc, BS, ti);
        const auto z = std::chrono::steady_clock::now();
        // (the first blocks: warm-up)
        if (b >= 50) t.push_back(std::chrono::duration<double>(z - a).count() / (BS / 48000.0) * 100.0);
    }
    std::sort(t.begin(), t.end());
    double m = 0;
    for (double x : t) m += x;
    m /= (double)t.size();
    std::printf("fmt %d: load mean %.1f %%  p99 %.1f %%  max %.1f %% of one core\n", fmt, m, t[(size_t)(t.size() * 0.99)],
                t.back());
    return 0;
}
