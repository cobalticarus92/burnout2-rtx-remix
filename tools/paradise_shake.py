"""Reads Paradise's recorded boost shake out of your own copy of the game.

python -I tools/paradise_shake.py <CAMERAS.BUNDLE> <data/local/paradise-camera-shake.txt>
Writes 119 lines of "tip side roll", 30 a second. The take is "Shake_2", the one
the chase camera asks for. PC (little-endian) copies only.
"""
import struct
import sys


def read(path):
    data = open(path, "rb").read()
    if data[:4] != b"bnd2":
        raise SystemExit("not a Paradise bundle")
    for i in range(struct.unpack_from("<I", data, 0x10)[0]):
        entry = struct.unpack_from("<16I", data, 0x30 + i * 0x40)
        if entry[14] == 0x41:
            break
    else:
        raise SystemExit("no camera takes in this file")
    takes = data[0xB0 + entry[10]:]
    for i in range(struct.unpack_from("<I", takes, 0)[0]):
        at = struct.unpack_from("<Q", takes, 16 + i * 24 + 8)[0]
        if takes[at + 12:at + 44].split(b"\0")[0] == b"Shake_2":
            return decode(takes, at)
    raise SystemExit("Shake_2 not found")


def decode(takes, at):
    counts = struct.unpack_from("<24H", takes, at + 52)
    intervals, keys = counts[22], counts[23]
    offset = (at + 100 + 2 * (intervals - 2) + 2 * (intervals - 1) + 3) & ~3
    columns = []
    for _ in range(3):
        raw = struct.unpack_from(">%dH" % keys, takes, offset)
        columns.append([(v - 32767) / (32768 if v >= 32767 else 32767) for v in raw])
        offset += (16 * keys + 31 >> 3) & ~3
    return list(zip(*columns))


if __name__ == "__main__":
    with open(sys.argv[2], "w") as out:
        for key in read(sys.argv[1]):
            out.write("%.6f %.6f %.6f\n" % key)
