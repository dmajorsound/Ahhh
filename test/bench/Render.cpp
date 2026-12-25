// SOUND REFERENCE (no GUI): ahhtools render case.txt out.f64
//   Renders one reference case through the generated engine at 48 kHz in blocks of 256 and writes the output as raw
//   float64, all channels interleaved. The case file holds "slider value" lines; slider 136 sets the output format
//   (0 stereo ... 8 9.1.6, see CLAUDE.md), and the engine then sees a track of that format (as AHH_TEST_HOSTFMT does).
//   The input is built in here, so every machine renders the same thing: 3 s, on L and R only (the other input
//   channels are silent, as on a surround track with a stereo source) -
//     0.002 s  an impulse (0.9 left, 0.5 right)
//     0.5 s    a 100 ms noise burst (a fixed pseudo-random sequence, different on L and R)
//     1.25 s   a 1 s log sweep 40 Hz ... 16 kHz (R slightly detuned, so L and R are not the same)
//   A line "-1 mask" puts the signal on other channels of a surround input: bit 0 L, 1 R, 2 C, 3 LFE, 4 Ls ... (the even bits
//   from 4 on = left: the L signal, C and LFE too; the others the R signal). The engine then knows that the input is surround.
//   A line "-2 seconds" starts a change while it plays: the sliders after it are set at that time (from the next block on).
//   A line "-3 hertz" plays a steady sine on both sides instead - a click or a zipper noise stands out against it.
//   test/golden.py turns the output into a fingerprint and compares it with test/golden/.
#include "engine.h"
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <vector>

int render_main(int argc, char** argv) {
    if (argc < 3) {
        std::printf("usage: ahhtools render case.txt out.f64\n");
        return 1;
    }
    // the case: slider number and value per line
    std::vector<std::pair<int, double>> sl;
    struct Change {   // a slider set while it plays
        double time;
        int slider;
        double value;
    };
    std::vector<Change> changes;
    double changeTime = -1.0, sine = 0.0;
    int fmt = 0, inputMask = 0;
    if (FILE* pf = std::fopen(argv[1], "r")) {
        int n;
        double v;
        while (std::fscanf(pf, "%d %lf", &n, &v) == 2) {
            if (n == -1) {
                inputMask = (int)v;
                continue;
            }
            if (n == -2 || n == -3) {
                (n == -2 ? changeTime : sine) = v;
                continue;
            }
            if (changeTime >= 0) {
                changes.push_back({ changeTime, n, v });
                continue;
            }
            sl.push_back({ n, v });
            if (n == 136) fmt = (int)v;
        }
        std::fclose(pf);
    } else {
        std::printf("cannot read %s\n", argv[1]);
        return 1;
    }
    if (fmt < 0 || fmt > 8) fmt = 0;
    // channels per output format: stereo, 5.1, 7.1, 5.1.2, 5.1.4, 7.1.2, 7.1.4, 9.1.4, 9.1.6
    static const int chs[9] = { 2, 6, 8, 8, 10, 10, 12, 14, 16 };
    const int nc = chs[fmt];
    // the track format, before the engine reads it for the first time
    static char fb[8];
    std::snprintf(fb, sizeof fb, "%d", fmt);
    setenv("AHH_TEST_HOSTFMT", fb, 1);

    const int SR = 48000, BS = 256, N = SR * 3;
    // the input signal (see above); the noise is a 32-bit linear congruential sequence, the same on every machine
    std::vector<double> L(N, 0.0), R(N, 0.0);
    L[100] = 0.9;
    R[100] = 0.5;
    uint32_t seed = 12345;
    auto rnd = [&seed]() {
        seed = seed * 1664525u + 1013904223u;
        return (double)(seed >> 8) / 8388608.0 - 1.0;
    };
    for (int i = SR / 2; i < SR / 2 + SR / 10; i++) {
        L[(size_t)i] = 0.3 * rnd();
        R[(size_t)i] = 0.3 * rnd();
    }
    const double f0 = 40, f1 = 16000, T = 1.0, k = std::log(f1 / f0);
    for (int i = 0; i < SR; i++) {
        const double t = (double)i / SR, ph = 2 * M_PI * f0 * T / k * (std::exp(t / T * k) - 1);
        L[(size_t)(SR + SR / 4 + i)] += 0.4 * std::sin(ph);
        R[(size_t)(SR + SR / 4 + i)] += 0.3 * std::sin(ph * 1.01);
    }
    if (sine > 0)
        for (int i = 0; i < N; i++) L[(size_t)i] = R[(size_t)i] = 0.3 * std::sin(2 * M_PI * sine * i / SR);

    ahh::Engine e;
    e.setSampleRate(SR);
    e.setBlockSize(BS);
    for (auto& s : sl) e.setSlider(s.first, s.second);
    if (inputMask) e.inputChannels = nc;
    // input pins: L and R carry the signal, the rest of the track's channels are silent
    std::vector<std::vector<double>> ib((size_t)nc, std::vector<double>(BS, 0.0)), ob((size_t)nc, std::vector<double>(BS));
    std::vector<const double*> in((size_t)nc);
    std::vector<double*> out((size_t)nc);
    for (int c = 0; c < nc; c++) {
        in[(size_t)c] = ib[(size_t)c].data();
        out[(size_t)c] = ob[(size_t)c].data();
    }
    std::vector<double> res((size_t)N * nc);
    ahh::TimeInfo ti;
    for (int pos = 0; pos < N; pos += BS) {
        const int nf = N - pos < BS ? N - pos : BS;
        for (int i = 0; i < nf; i++) {
            for (int c = 0; c < nc; c++)
                if ((inputMask ? inputMask : 3) >> c & 1)
                    ib[(size_t)c][(size_t)i] = (c == 1 || (c > 4 && c % 2) ? R : L)[(size_t)(pos + i)];
        }
        ti.position = (double)pos / SR;
        for (const Change& c : changes)
            if (c.time * SR > pos - BS && c.time * SR <= pos) e.setSlider(c.slider, c.value);
        ti.beat = ti.position * 2;
        e.process(in.data(), out.data(), nc, nc, nf, ti);
        for (int i = 0; i < nf; i++)
            for (int c = 0; c < nc; c++) res[(size_t)(pos + i) * nc + c] = ob[(size_t)c][(size_t)i];
    }
    std::ofstream o(argv[2], std::ios::binary);
    o.write((const char*)res.data(), (std::streamsize)(res.size() * sizeof(double)));
    std::printf("%s: %d channels, %d frames\n", argv[1], nc, N);
    return 0;
}
