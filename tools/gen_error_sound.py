#!/usr/bin/env python3
import math
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "usr" / "lib" / "sounds_error.c"
SR = 22050
DUR = 0.72
FRAMES = int(SR * DUR)


def note(buf, start, dur, freq, amp, tau, harmonic=0.22, octave=0.0):
    off = int(start * SR)
    n = min(int(dur * SR), FRAMES - off)
    for i in range(n):
        t = i / SR
        if t < 0.004:
            env = 0.5 - 0.5 * math.cos(math.pi * t / 0.004)
        else:
            env = math.exp(-(t - 0.004) / tau)
        if t > dur - 0.035:
            env *= max(0.0, (dur - t) / 0.035)
        w = 2.0 * math.pi * freq * t
        v = math.sin(w)
        if harmonic:
            v += harmonic * math.sin(2.0 * w) * math.exp(-t / (tau * 0.55))
            v += harmonic * 0.35 * math.sin(3.0 * w) * math.exp(-t / (tau * 0.35))
        if octave:
            v += octave * math.sin(0.5 * w)
        buf[off + i] += amp * env * v


def main():
    left = [0.0] * FRAMES
    right = [0.0] * FRAMES
    note(left, 0.000, 0.36, 659.25, 0.55, 0.110, harmonic=0.24, octave=0.18)
    note(right, 0.000, 0.36, 659.25, 0.55, 0.110, harmonic=0.24, octave=0.18)
    note(left, 0.215, 0.505, 523.25, 0.62, 0.150, harmonic=0.24, octave=0.20)
    note(right, 0.215, 0.505, 523.25, 0.62, 0.150, harmonic=0.24, octave=0.20)
    peak = max(max(abs(v) for v in left), max(abs(v) for v in right)) or 1.0
    gain = 0.46 * 32767.0 / peak
    stereo = []
    for i in range(FRAMES):
        stereo.append(max(-32768, min(32767, int(round(left[i] * gain)))))
        stereo.append(max(-32768, min(32767, int(round(right[i] * gain)))))
    samples = len(stereo)
    lines = ['#include "lib/sounds.h"', 'const short freax_error_pcm[] = {']
    for i in range(0, samples, 20):
        lines.append(','.join(str(x) for x in stereo[i:i + 20]) + ',')
    lines.append('};')
    lines.append('const unsigned freax_error_samples = %d;' % samples)
    OUT.write_text('\n'.join(lines) + '\n')
    print("error sound:", OUT, "samples=%d %.2fs peak=%d" %
          (samples, samples / 2 / SR, int(round(0.46 * 32767.0))))


if __name__ == "__main__":
    main()
