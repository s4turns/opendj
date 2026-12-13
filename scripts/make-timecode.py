#!/usr/bin/env python3
#
# This file is part of OpenDJ. See LICENSE for terms(GPLv3 or later).
# Copyright(C) 2026 The OpenDJ contributors.
#
# Writes a control signal as a WAV file, to try record control without a
# turntable: play it from a phone, a CDJ or a second computer into the inputs a
# deck's turntable is set to, and the deck follows it as it would a record.
#
#     python3 scripts/make-timecode.py [-o timecode.wav] [--minutes 10] [--rate 44100]
#
# The signal is a 1000 Hz tone, left and right a quarter of a cycle apart, with
# a code of OpenDJ's own written in its loudness, the same as the tests use. It
# reads like a record at 33 1/3, so choose 33 and calibrate as usual. A CDJ must
# have its own key lock(master tempo) off, or its pitch fader will not reach
# the signal.

import argparse
import array
import math
import sys
import wave

CARRIER_HZ = 1000.0
LOUDNESS = 0.5


def code_bits():
    """The code, one bit to a cycle of the tone: a 20-bit shift register with
    taps at bits 0 and 17, which repeats only after a million cycles."""
    taps = (1 << 17) | 1
    state = 1

    while True:
        yield state & 1
        tapped = state & taps
        parity = ((tapped >> 17) ^ tapped) & 1
        state = (state >> 1) | (parity << 19)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("-o", "--output", default="timecode.wav")
    parser.add_argument("--minutes", type=float, default=10.0)
    parser.add_argument("--rate", type=int, default=44100, choices=[44100, 48000, 96000])
    args = parser.parse_args()

    if not 0.0 < args.minutes <= 60.0:
        sys.exit("--minutes must be more than 0 and at most 60")

    num_samples = int(args.minutes * 60.0 * args.rate)
    step = 2.0 * math.pi * CARRIER_HZ / args.rate
    bits = code_bits()
    bit = next(bits)
    cycle = 0

    with wave.open(args.output, "wb") as out:
        out.setnchannels(2)
        out.setsampwidth(2)
        out.setframerate(args.rate)

        chunk = array.array("h")

        for i in range(num_samples):
            theta = i * step

            # Each new cycle of the tone carries the next bit.
            while theta >= 2.0 * math.pi * (cycle + 1):
                cycle += 1
                bit = next(bits)

            # A 0 makes the cycle a little quieter in its middle; a 1 leaves it.
            level = LOUDNESS * (1.0 if bit else 1.0 - 0.25 * (1.0 - math.cos(theta)))
            chunk.append(int(round(-math.cos(theta) * level * 32767.0)))
            chunk.append(int(round(math.sin(theta) * level * 32767.0)))

            if len(chunk) >= 2 * 65536:
                out.writeframes(chunk.tobytes())
                chunk = array.array("h")

        out.writeframes(chunk.tobytes())

    print(f"Wrote {args.minutes:g} minutes to {args.output}")


if __name__ == "__main__":
    main()
