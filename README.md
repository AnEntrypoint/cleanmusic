# CleanMusic

Removes steady background noise from a microphone or instrument, live. You record a few seconds of silence, it learns the noise, then takes it out of everything that follows.

## Two modes

| Mode | Added latency | Use |
|---|---|---|
| Zero latency (default) | 0 samples | monitoring, playing, calls |
| Studio | 4096 samples (85 ms at 48 kHz) | streaming with delayed video, offline work |

In the app the two modes are a checkbox and the optional limiter adds about 1 ms. As plugins they are two entries, **CleanMusic** (0 latency) and **CleanMusic Studio** (4096 samples), so the latency never changes while a host is running. The plugin limiter adds no delay. Your audio device buffers add their own delay on top.

Downloads are on the [releases page](https://github.com/AnEntrypoint/cleanmusic/releases).

## What is in a release

- A desktop app for Windows, macOS and Linux
- VST3, CLAP and LV2 plugins
- A command-line tool: `cleanmusic-cli in.wav out.wav --noise 0 3`

## Virtual microphone

| System | How |
|---|---|
| Linux | press **Create virtual mic** in the app, then pick `CleanMusicMic` in your other program (PipeWire or PulseAudio) |
| macOS | install the separate `cleanmusic-macos-driver` download, send the app's output to `CleanMusic 2ch`, pick it as the microphone |
| Windows | install [VB-CABLE](https://vb-audio.com/Cable/), send the app's output to `CABLE Input`, pick `CABLE Output` as the microphone. This project has no signed driver of its own |

The builds are not signed with a paid developer certificate, so Windows SmartScreen and macOS Gatekeeper will warn.

Without a window: `cleanmusic-app --headless --virtual-mic --learn 3` creates the Linux virtual microphone, learns from the first 3 seconds and runs until Ctrl+C.

## Using it

1. Choose your input and output, then Start.
2. Stay silent and press **Learn noise**.
3. Set **Reduction** to taste. 18 dB is the default.

In a plugin host, switch **Learn noise** on during silence, then off.

## Build

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build
```

The dependencies (DPF, miniaudio, GLFW, Dear ImGui) are downloaded at configure time.

## Embedding on a DSP

`src/core/cm.c` and `cm.h` are C99 with no allocation and no dependencies beyond `libm`. Allocate one `cm_denoiser` statically, call `cm_init`, then `cm_process` with any block size. The struct is large because it keeps the noise-learning history; lower `CM_LEARN_FRAMES` on small parts.
