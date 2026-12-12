#!/usr/bin/env python3
"""Check that a tone dominates part of a WAV written by MSDOS_SOUND_WAV.

    wavcheck.py file.wav START END FREQ [left|right]

Between START and END seconds (left channel unless "right"), the power at
FREQ Hz must be well above the power at 0.8x and 1.25x FREQ, and the signal
not silent. FREQ 0: the channel must be silent instead.
"""
import math
import struct
import sys


def goertzel(samples, rate, freq):
    w = 2 * math.pi * freq / rate
    c = 2 * math.cos(w)
    s1 = s2 = 0.0
    for x in samples:
        s0 = x + c * s1 - s2
        s2, s1 = s1, s0
    return s1 * s1 + s2 * s2 - c * s1 * s2


def main():
    path, a, b, freq = sys.argv[1], float(sys.argv[2]), float(sys.argv[3]), float(sys.argv[4])
    d = open(path, 'rb').read()
    rate = struct.unpack_from('<I', d, 24)[0]
    n = (len(d) - 44) // 4
    ch = 1 if len(sys.argv) > 5 and sys.argv[5] == 'right' else 0
    left = struct.unpack_from('<%dh' % (n * 2), d, 44)[ch::2]
    seg = left[int(a * rate):int(b * rate)]
    if len(seg) < rate // 20:
        print('only %.2f s of audio' % (n / rate))
        sys.exit(1)
    mean = sum(seg) / len(seg)
    seg = [x - mean for x in seg]
    rms = math.sqrt(sum(x * x for x in seg) / len(seg))
    if freq == 0:
        if rms > 50:
            print('rms %.0f, expected silence' % rms)
        sys.exit(0 if rms <= 50 else 1)
    p = goertzel(seg, rate, freq)
    lo = goertzel(seg, rate, freq * 0.8)
    hi = goertzel(seg, rate, freq * 1.25)
    ok = rms > 500 and p > 10 * lo and p > 10 * hi
    if not ok:
        print('rms %.0f, power at %.0f Hz %.3g vs %.3g / %.3g' % (rms, freq, p, lo, hi))
    sys.exit(0 if ok else 1)


main()
