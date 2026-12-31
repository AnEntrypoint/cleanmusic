import math
import random
import struct
import subprocess
import sys
import tempfile
import wave
from pathlib import Path

RATE = 48000


def rms(samples):
    return math.sqrt(sum(s * s for s in samples) / len(samples))


def read_float_wav(path):
    data = path.read_bytes()
    at = data.index(b"data")
    size = struct.unpack_from("<I", data, at + 4)[0]
    return struct.unpack_from("<%df" % (size // 4), data, at + 8)


with tempfile.TemporaryDirectory() as folder:
    source, target = Path(folder) / "in.wav", Path(folder) / "out.wav"
    random.seed(1)
    values = [int(32767 * 0.025 * random.uniform(-1, 1)) for _ in range(RATE * 3)]
    with wave.open(str(source), "wb") as w:
        w.setnchannels(2)
        w.setsampwidth(2)
        w.setframerate(RATE)
        w.writeframes(b"".join(struct.pack("<hh", v, v) for v in values))
    for extra in ([], ["--studio"]):
        subprocess.run([sys.argv[1], str(source), str(target), "--noise", "0", "1.5", *extra], check=True)
        out = read_float_wav(target)
        assert len(out) == len(values) * 2, (len(out), len(values))
        change = 20 * math.log10(rms(out[RATE * 4:]) / rms([v / 32768 for v in values[RATE * 2:]]))
        print("noise change dB", extra, round(change, 1))
        assert change < -12, change
