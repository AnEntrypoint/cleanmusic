import ctypes as C
import math
import random
import re
import sys
from pathlib import Path

RATE = 48000
BLOCK = 128


class Feature(C.Structure):
    _fields_ = [("uri", C.c_char_p), ("data", C.c_void_p)]


class Option(C.Structure):
    _fields_ = [("context", C.c_int), ("subject", C.c_uint32), ("key", C.c_uint32), ("size", C.c_uint32), ("type", C.c_uint32), ("value", C.c_void_p)]


MapFunction = C.CFUNCTYPE(C.c_uint32, C.c_void_p, C.c_char_p)


class UridMap(C.Structure):
    _fields_ = [("handle", C.c_void_p), ("map", MapFunction)]


ScheduleFunction = C.CFUNCTYPE(C.c_int, C.c_void_p, C.c_uint32, C.c_void_p)


class Schedule(C.Structure):
    _fields_ = [("handle", C.c_void_p), ("schedule_work", ScheduleFunction)]


class Descriptor(C.Structure):
    _fields_ = [
        ("uri", C.c_char_p),
        ("instantiate", C.CFUNCTYPE(C.c_void_p, C.c_void_p, C.c_double, C.c_char_p, C.c_void_p)),
        ("connect_port", C.CFUNCTYPE(None, C.c_void_p, C.c_uint32, C.c_void_p)),
        ("activate", C.CFUNCTYPE(None, C.c_void_p)),
        ("run", C.CFUNCTYPE(None, C.c_void_p, C.c_uint32)),
        ("deactivate", C.CFUNCTYPE(None, C.c_void_p)),
        ("cleanup", C.CFUNCTYPE(None, C.c_void_p)),
    ]


urids = {}


def map_uri(_, uri):
    return urids.setdefault(uri, len(urids) + 1)


def urid(name):
    return map_uri(None, name.encode())


def ports(bundle):
    text = "".join(p.read_text() for p in sorted(bundle.glob("*.ttl")) if p.name != "manifest.ttl")
    found = {}
    for block in re.findall(r"\[([^\[\]]*?lv2:index[^\[\]]*(?:\[[^\]]*\][^\[\]]*)*)\]", text):
        index = int(re.search(r"lv2:index\s+(\d+)", block).group(1))
        symbol = re.search(r'lv2:symbol\s+"([^"]+)"', block).group(1)
        default = re.search(r"lv2:default\s+([-\d.eE+]+)", block)
        kind = "atom" if "atom:AtomPort" in block else "audio" if "lv2:AudioPort" in block else "control"
        found[index] = (symbol, kind, "lv2:OutputPort" in block, float(default.group(1)) if default else 0.0)
    return found


def rms(v):
    return math.sqrt(sum(s * s for s in v) / len(v))


def main(bundle, uri):
    bundle = Path(bundle).resolve()
    binary = next(p for p in bundle.iterdir() if p.suffix in (".so", ".dylib", ".dll"))
    library = C.CDLL(str(binary))
    library.lv2_descriptor.restype = C.POINTER(Descriptor)
    library.lv2_descriptor.argtypes = [C.c_uint32]
    descriptor = library.lv2_descriptor(0).contents
    assert descriptor.uri.decode() == uri, descriptor.uri

    mapper = UridMap(None, MapFunction(map_uri))
    block = C.c_int32(BLOCK)
    rate = C.c_float(RATE)
    integer, floating = urid("http://lv2plug.in/ns/ext/atom#Int"), urid("http://lv2plug.in/ns/ext/atom#Float")
    options = (Option * 4)(
        Option(0, 0, urid("http://lv2plug.in/ns/ext/buf-size#maxBlockLength"), 4, integer, C.cast(C.byref(block), C.c_void_p)),
        Option(0, 0, urid("http://lv2plug.in/ns/ext/buf-size#nominalBlockLength"), 4, integer, C.cast(C.byref(block), C.c_void_p)),
        Option(0, 0, urid("http://lv2plug.in/ns/ext/parameters#sampleRate"), 4, floating, C.cast(C.byref(rate), C.c_void_p)),
        Option(),
    )
    schedule = Schedule(None, ScheduleFunction(lambda handle, size, data: 0))
    features = [
        Feature(b"http://lv2plug.in/ns/ext/worker#schedule", C.cast(C.byref(schedule), C.c_void_p)),
        Feature(b"http://lv2plug.in/ns/ext/urid#map", C.cast(C.byref(mapper), C.c_void_p)),
        Feature(b"http://lv2plug.in/ns/ext/options#options", C.cast(options, C.c_void_p)),
        Feature(b"http://lv2plug.in/ns/ext/buf-size#boundedBlockLength", None),
    ]
    array = (C.POINTER(Feature) * (len(features) + 1))(*[C.pointer(f) for f in features], None)
    handle = descriptor.instantiate(C.addressof(descriptor), RATE, (str(bundle) + "/").encode(), C.cast(array, C.c_void_p))
    assert handle, "instantiate failed"

    buffers, controls, inputs, outputs = {}, {}, [], []
    atoms = []
    for index, (symbol, kind, is_output, default) in sorted(ports(bundle).items()):
        if kind == "audio":
            buffers[index] = (C.c_float * BLOCK)()
            (outputs if is_output else inputs).append(buffers[index])
        elif kind == "atom":
            buffers[index] = (C.c_uint32 * 16384)()
            atoms.append((buffers[index], is_output))
        else:
            buffers[index] = (C.c_float * 1)(default)
            controls[symbol] = buffers[index]
        descriptor.connect_port(handle, index, C.cast(buffers[index], C.c_void_p))

    random.seed(1)
    seconds = 12
    signal = [0.025 * random.uniform(-1, 1) + (0.1 * math.sin(2 * math.pi * 440 * i / RATE) if i >= 6 * RATE else 0.0) for i in range(seconds * RATE)]
    result = []
    descriptor.activate(handle)
    for start in range(0, len(signal) - BLOCK + 1, BLOCK):
        controls["learn"][0] = 1.0 if RATE <= start < 4 * RATE else 0.0
        for buffer, is_output in atoms:
            if is_output:
                buffer[0], buffer[1] = 65000, urid("http://lv2plug.in/ns/ext/atom#Chunk")
            else:
                buffer[0], buffer[1], buffer[2], buffer[3] = 8, urid("http://lv2plug.in/ns/ext/atom#Sequence"), 0, 0
        for buffer in inputs:
            buffer[:] = signal[start:start + BLOCK]
        descriptor.run(handle, BLOCK)
        result.extend(outputs[0][:])
    latency = int(controls["lv2_latency"][0]) if "lv2_latency" in controls else 0
    descriptor.deactivate(handle)
    descriptor.cleanup(handle)

    def change(a, b):
        return 20 * math.log10(rms(result[a * RATE + latency:b * RATE]) / rms(signal[a * RATE:b * RATE - latency]))

    noise, tone = change(5, 6), change(8, 11)
    print(uri, "latency", latency, "noise change dB", round(noise, 1), "tone change dB", round(tone, 1))
    assert noise < -12, noise
    assert abs(tone) < 1, tone


main(sys.argv[1], sys.argv[2])
