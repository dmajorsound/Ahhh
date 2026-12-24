// Fractional delay reads: the value a delay line held d samples ago, for any fractional d (the script's dlyread and
// dlyreadhq). Used for everything that moves or sits between two samples: taps, reverb lines, the Delay module.
//
// Quality: an 8-point windowed sinc (Kaiser), flat within 0.4 dB up to 16 kHz at 48 kHz for every fraction; "hq" reads 16
// points, flat within 0.05 dB to 18 kHz. A sinc needs samples after the read point: delays shorter than half its length
// fall back (16 -> 8 -> 4-point Hermite).
//
// Rationale (2026-11-26): 1.0.6 brought the 8-point windowed sinc (Hermite lost up to 3.3 dB at 16 kHz, and the loss changed
// with the position, so moving sources went dull and slightly unsteady), 1.1.0 the 16-point reads for direct sound, first
// reflections and the delay module.
#pragma once
#include <cstdint>
#include "simd.h"

namespace ahh {

// a circular buffer of n samples (n >= 32) and its write position
struct DelayLine {
    const double* b;
    int64_t n;
    double w;
};

// Reads several delays, two at a time: read() puts the value into *out - at the latest when finish() is called, so nothing
// may use *out or write to the lines in between.
// Rationale (2026-12-23, performance): the delay reads were the biggest single item in the profile (23 to 32 % of the
// audio load). Two reads of the same length share one pass through the processor's two lanes; same numbers, same order.
class DelayReader {
public:
    DelayReader();
    void read(const DelayLine& line, double delay, bool hq, double* out);
    void finish();

private:
    // one sinc read that is waiting for a partner: its samples, the table row (coefficients, then the steps to the next
    // row) and how far it is between the two rows
    struct Job {
        const double* x = nullptr;
        const double* row = nullptr;
        double f = 0.0;
        double* out = nullptr;
    };
    template <int TAPS> void add(const double* table, const DelayLine& line, int64_t i0, double t, double* out, Job& waiting);

    const double *table8, *table16;
    Job wait8, wait16;
    double wrap8[8], wrap16[16];   // the samples of a waiting read that crosses the end of its buffer, in one piece
};

// a single read
double delayRead(const DelayLine& line, double delay, bool hq);

// n (at most 32) samples in a row, the first one read delay samples before line.w; over the block the delay moves on to delayEnd.
// Both delays at least n + 4 samples, and less than half a sample apart: the value in between is a blend of the two reads.
// Rationale (2026-12-24, performance): the reverb of Channels has up to 120 lines. With one set of coefficients per block
// the reads cost about a third of single ones.
void delayReadBlock(const DelayLine& line, double delay, double delayEnd, double* out, int n);

}   // namespace ahh
