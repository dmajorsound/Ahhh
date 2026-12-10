#!/usr/bin/env python3
# Distortion of a test/bench "ahhtools hot" render: twotone.py out.f64 channels [channel]
# Prints per channel the peak and how far the distortion products (harmonics of 60 Hz and 1 kHz, intermodulation
# around 1 kHz) lie below the two tones - the last second, Hann window. Bigger number = cleaner.
import sys, numpy as np
x = np.fromfile(sys.argv[1]).reshape(-1, int(sys.argv[2]))[-48000:]
chans = [int(sys.argv[3])] if len(sys.argv) > 3 else range(x.shape[1])
for c in chans:
    s = x[:, c]
    pk = abs(s).max()
    if pk < 1e-6: continue
    S = abs(np.fft.rfft(s * np.hanning(len(s)))) ** 2
    band = lambda f: S[f - 3:f + 4].sum()   # (1 Hz bins)
    fund = band(60) + band(1000)
    prod = sum(band(f) for f in (120, 180, 240, 300, 880, 1120, 760, 1240, 940, 1060, 2000, 3000))
    print('ch %2d  peak %6.2f dBFS  distortion %5.1f dB below' % (c, 20 * np.log10(pk), -10 * np.log10(prod / fund)))
