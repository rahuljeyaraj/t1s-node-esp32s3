#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Rahul Jeyaraj
# SPDX-License-Identifier: Apache-2.0
"""Turns a WAV file into the track of the console's "music".

The node streams the track from its partition music. This tool writes
the partition's contents: a 16-byte header and the frames as 16-bit
mono PCM, as src/music.h describes. A stereo file is mixed down to mono,
the mean of left and right. Needs Python 3.8 or later and nothing else.

  music-image.py track.wav .pio/music.bin

The file must be 16-bit PCM at 44100 or 48000 Hz, mono or stereo. The
tool reads the partition's offset and size from partitions.csv, and
prints the command that writes the track into the flash.
"""

import argparse
import array
import os
import struct
import sys
import wave

RATES = (44100, 48000)
VERSION = 1
# "MONO", version, 0, rate, frames; little-endian.
HDR = struct.Struct("<4sHHII")
PART = "music"
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TABLE = os.path.join(ROOT, "partitions.csv")


def partition():
    """Returns the offset and size of the partition music."""
    try:
        with open(TABLE, encoding="utf-8") as f:
            for line in f:
                cols = [c.strip() for c in line.split("#")[0].split(",")]
                if cols[0] == PART:
                    return int(cols[3], 0), int(cols[4], 0)
    except OSError as e:
        sys.exit(f"music-image: {e}")
    sys.exit(f"music-image: {TABLE} has no partition {PART}")


def load(path):
    """Returns the rate and the frames, as 16-bit mono samples."""
    try:
        w = wave.open(path, "rb")
    except (OSError, EOFError, wave.Error) as e:
        sys.exit(f"music-image: {path}: {e}")
    with w:
        if w.getcomptype() != "NONE" or w.getsampwidth() != 2:
            sys.exit(f"music-image: {path}: not 16-bit PCM")
        rate = w.getframerate()
        if rate not in RATES:
            sys.exit(f"music-image: {path}: {rate} Hz; use 44100 or "
                     "48000 Hz")
        ch = w.getnchannels()
        if ch not in (1, 2):
            sys.exit(f"music-image: {path}: {ch} channels; use 1 or 2")
        data = w.readframes(w.getnframes())
    pcm = array.array("h")
    pcm.frombytes(data)
    if sys.byteorder != "little":
        pcm.byteswap()
    if ch == 2:
        pcm = array.array("h", ((left + right) >> 1 for left, right in
                                zip(pcm[0::2], pcm[1::2])))
    return rate, pcm


def mmss(s):
    return f"{int(s) // 60}:{int(s) % 60:02d}"


def main():
    p = argparse.ArgumentParser(
        description="Turn a WAV file into the node's track.")
    p.add_argument("wav", help="WAV file: 16-bit PCM, 44100 or 48000 Hz")
    p.add_argument("out", help="the file to write, for example "
                   ".pio/music.bin")
    a = p.parse_args()

    offset, size = partition()
    rate, pcm = load(a.wav)
    if len(pcm) == 0:
        sys.exit(f"music-image: {a.wav}: no frames")
    room = (size - HDR.size) // 2
    if len(pcm) > room:
        sys.exit(f"music-image: {a.wav}: {mmss(len(pcm) / rate)} of "
                 f"music; the partition holds {mmss(room / rate)} at "
                 f"{rate} Hz")
    if sys.byteorder != "little":
        pcm.byteswap()
    try:
        with open(a.out, "wb") as f:
            f.write(HDR.pack(b"MONO", VERSION, 0, rate, len(pcm)))
            f.write(pcm.tobytes())
    except OSError as e:
        sys.exit(f"music-image: {e}")
    print(f"{a.out}: {mmss(len(pcm) / rate)} at {rate} Hz, mono, "
          f"{HDR.size + 2 * len(pcm)} bytes, for the partition {PART} "
          f"at {offset:#x}")
    print("Write it into the node's flash with:")
    print(f"  pio pkg exec -p tool-esptoolpy -- esptool.py --chip esp32s3 "
          f"write_flash {offset:#x} {a.out}")


if __name__ == "__main__":
    main()
