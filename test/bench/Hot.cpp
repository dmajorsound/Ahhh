// DISTORTION with a hot input (no GUI): ahhtools hot fmt out.f64 amplitude [slider value]...
//   two tones (60 Hz 0.6 + 1 kHz 0.4) x amplitude on L and R for 4 s; writes the output as raw float64, all channels
//   interleaved; GUARD=1 switches the Input Guard on. Analyse with tools/twotone.py (distortion products, peaks).
#include <juce_core/juce_core.h>
#include "engine.h"
#include <cmath>
#include <fstream>
int hot_main(int argc, char** argv) {
    if (argc < 4) {
        std::printf("usage: ahhtools hot fmt out.f64 amplitude [slider value]...\n");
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
    const double amp = atof(argv[3]);
    ahh::Engine e;
    e.setSampleRate(48000);
    e.setBlockSize(BS);
    e.setSlider(136, fmt);
    for (int i = 4; i + 1 < argc; i += 2) e.setSlider(atoi(argv[i]), atof(argv[i + 1]));
    std::vector<double> L(BS), R(BS);
    std::vector<std::vector<double>> ob(16, std::vector<double>(BS));
    const double* in[2] = { L.data(), R.data() };
    double* out[16];
    for (int i = 0; i < 16; i++) out[i] = ob[(size_t)i].data();
    ahh::TimeInfo ti;
    std::ofstream f(argv[2], std::ios::binary);
    const bool guard = getenv("GUARD") != nullptr;
    for (int b = 0; b < 48000 * 4 / BS; b++) {
        if (guard && b == 2) e.gen->mem.begin()[(int)e.gen->g_vopt + 68] = 1;   // (vopt[68] = Input Guard on)
        for (int i = 0; i < BS; i++) {
            const long n = (long)b * BS + i;
            const double w = 2 * 3.14159265358979 * n / 48000.0;
            L[(size_t)i] = R[(size_t)i] = amp * (0.6 * std::sin(60 * w) + 0.4 * std::sin(1000 * w));
        }
        ti.position = b * BS / 48000.0;
        e.process(in, out, 2, nc, BS, ti);
        for (int i = 0; i < BS; i++)
            for (int c = 0; c < nc; c++) f.write((const char*)&ob[(size_t)c][(size_t)i], 8);
    }
    return 0;
}
