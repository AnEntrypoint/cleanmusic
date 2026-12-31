# Facts that the code does not state

- The offline reference for `CM_MODE_EXACT` is a log-spectral-amplitude estimator (decision-directed, 4096-point sqrt-Hann STFT, hop 1024). The C engine nulled against that PyTorch reference to -106 dB.
- `CM_MODE_ZERO` applies the same per-bin gains as a minimum-phase FIR. Its waveform differs from the exact mode because of phase, so compare the two by magnitude spectrum, never by subtraction.
- The noise profile is power per bin relative to the sqrt-Hann window energy. The zero mode rescales it for its own analysis window.
- Audio-thread code must not allocate. The profile median is solved a few bins per hop for that reason.
- No driver for a Windows virtual device ships here: Windows loads only signed audio drivers.
- The macOS device is BlackHole (GPL-3.0) built in CI under another name. It stays a separate download.
- `cmake/patch-dpf.cmake` fixes DPF's CLAP wrapper, which otherwise starts from a latency of 0 and so reports a fixed non-zero latency as a change outside `activate`. Drop it once DPF does this itself.
- Plugin latency is fixed per plugin, because DPF cannot change it legally while a host is running.
- Never commit recordings or noise profiles taken from anyone's recordings.
