# The Little Elephant · TZFM Complex Oscillator

Professional-grade VST3/AU port of the Electron Elephant. Mono TZFM complex
oscillator voice, built for Ableton Live on Apple Silicon.

```
dsp/      the instrument — plain C++20, header-only, no JUCE, no allocation after prepare()
tests/    offline harness (Catch2): renders the DSP, FFTs it, asserts on aliasing / DC / finiteness
tools/    le_render — renders any setting to a float WAV for Pro-Q / Live
plugin/   JUCE wrapper: parameters, MIDI, state, latency, editor
```

## Status (step 4 of the plan — the full voice)

The whole voice is in, each piece with its test and its parity entry:

- **Oscillator** (step 3): TZFM core, TIMBRE fold, CAR→MOD, HARD/SOFT sync
  with band-limited restarts, RING, MORPH SIN→TRI→SAW→SQR, 4× oversampling,
  log-domain GLIDE on both oscillators.
- **Carriers**: MORPH, **SSAW** (Szabo's JP-8000 model, 4-point BLEP) and
  **PLUCK** (the Rings-style string with the Electron's tuning compensation,
  Hermite-interpolated delay, rate-independent BRIGHT and noise levels, DUST).
- **PRE → wavefolder → DC block**: the Electron's exact curves; the fold
  feedback delay is a parameter (FOLD FB DELAY, default 2.9 ms = the
  Electron's one render quantum; down to 0.01 ms).
- **Drive → Ripples**: a circuit model of the Mutable Instruments Ripples
  (2020) — four SSI2164 integrator cells, LM13700 OTA tanh in the resonance
  path, feedforward compensation, op-amp rails — integrated with RK4 at the
  oversampled rate. DRIVE 25 % is exactly the Electron's input tanh; 0 % is
  nearly clean, 100 % is ×8. LP2 and BP2 are trimmed to the loudness the
  Electron's voices were built on (see `Ripples.h`).
- **Envelopes**: DECAY (RC, CURVE), BOUNCE (Peaks ball, analytic), ADSR —
  per-sample generators that reproduce the Electron's automation maths
  without its 24/32-segment approximations. Filter envelope, pitch envelope
  (log domain, on top of glide, both oscillators), velocity → FM / cutoff,
  key follow.
- **LFOs**: both, all eight shapes including Wogglebug and pink, every
  depth target, cross-rate modulation, tempo sync from Live's transport.
- **Plugin**: 86 parameters (IDs are permanent — see `Parameters.h`), mono
  last-note priority with legato on release, pitch bend, oversampling
  switch, state recall, latency reported.
- **Voices and presets** (start of step 5): the working editor has the twelve
  SEED voices and the three factory presets (PILONI, BELLS, ETHER) as
  buttons, and "Load Electron preset..." reads a JSON saved from the
  Electron app. PILONI restores the whole default patch; the other voices
  overlay their own settings on the current sound, as in the Electron. OUT
  is left alone by voice buttons. Reverb, delay and sequencer fields in a
  preset are ignored; synced LFOs follow Live's tempo. The preset data lives
  in `plugin/Presets/` and is compiled into the plugin.

- **The panel** (`plugin/ui/`): the interface is an HTML page shown in a
  WebView inside the plugin window (WKWebView on macOS; nothing to install).
  `index.html` is the panel; it makes no sound and talks only to
  `window.LE_HOST`. `bridge.js` is the host side of that object and the only
  file that knows about JUCE; `Source/PluginEditor.h` is the native end.
  Values cross in real units. The window resizes with a fixed 1200:760 shape.
  To change the look, edit `ui/index.html`, open it in a browser (it runs on
  a built-in mock host there), then rebuild the plugin.
  The shaper, filter and envelope displays are computed from the engine's own
  formulas (`Wavefolder.h`, `Ripples.h`, `Envelopes.h`); `ctest` runs
  `tools/ui/check_curves.js`, which compares the envelope and filter drawings
  with the engine (within 0.6 % and 0.06 dB). The meter is in dB (-48 to 0).
  The window opens at 120 % (1440 x 912) and remembers its size.
  The button at the right end of the header grows the panel to the largest
  size that fits the screen and puts it back (Esc also leaves). The header
  logo is the icon's artwork (`plugin/Resources/logo-header.png`, embedded
  in `index.html`).
  `LittleElephantSmoke --ui 30 ACID` opens the real editor with a held note
  and audio pumped from a thread, and prints what the host holds once a
  second: the way to check the bridge without a DAW.

Not yet: the Euclidean generator (step 6), saving presets from the plugin
and the inertial modulator (rest of step 5).

### Things decided while porting (each one is in the code's comments)

- The amplitude envelope starts **closed** (the Electron droned at engage).
- A new hit from silence attacks at once; from an audible level it fades
  2 ms first, as the Electron did on every hit.
- CURVE ≠ 0 decays start from the level the attack reached, not snapped to peak.
- The string's loop lowpass and noise bursts are defined at the Electron's
  44.1 kHz and mapped to the running rate, so BRIGHT and the pluck's
  loudness mean the same thing at 4×.
- Ripples' passband under resonance: the circuit model (as published) drops
  about 8 dB at 70 % knob (a Moog ladder: 13 dB; the Electron's ladder with
  its passband-gain hack: 4 dB). Hardware is reported to drop less; the
  feedforward gain is the one constant to revisit if an A/B against a real
  unit says so.

## Quality batch (December 2026)

Changes made after two outside reviews of the engine; each one has a test in
`tests/test_regressions.cpp`.

- **8x and 16x oversampling.** Two more half-band stages in front of the
  decimator. The factor steps down by itself above 768 kHz inside (16x at
  44.1/48 kHz, 8x at 88.2/96, 4x at 176.4/192). `tools/quality/voices_os.py`
  renders the twelve voices at 4x, 8x and 16x and reports how far each is from
  the 16x render, in fine detail and in third-octave band level.
- **Level is applied before the decimator**, ramped across the oversampled
  steps, so the envelope and the sound are delayed together.
- **Retrigger over a sounding note**: the oscillator's phase reset, the string's
  pluck and the filter and pitch envelopes wait for the end of the 2 ms fade.
- **Switches under a held note** (carrier, ring, filter mode): a 1.5 ms dip to
  silence, the switch there, 1.5 ms back.
- **DRIVE and OUT are smoothed** (5 ms).
- **TIMBRE fades in** over its first 1 % instead of switching on.
- **DUST** has the same density and loudness at every oversampling setting
  (it was 12 dB quieter at 4x than at 1x).
- **Per-voice level trims** (`voice_trim`, set by the SEED voice buttons from
  `seed-voices.json` "trims") bring each voice to the Electron's loudness.
- ADSR release during the attack, SUSTAIN 0 %, and the filter's substep limit
  at 1x/2x were fixed just before this batch.

Open, waiting for a listening decision: through-zero supersaw
(`-DLE_SSAW_SIGNED`), and the fundamental's dip between saw and square on MORPH.

## Build on the Mac Studio

The short way: `bash install-mac.sh` from this folder. It checks the tools,
builds, runs the tests, confirms the VST3 and AU are installed, and copies
the standalone app (with its icon, `plugin/Resources/`) to Applications.
The manual steps it runs are below.

Needs Xcode (command-line tools are enough) and CMake ≥ 3.22
(`brew install cmake`). First configure fetches JUCE 8.0.15 and Catch2 from
GitHub.

```
cd little-elephant
cmake -B build -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES=arm64
cmake --build build -j
ctest --test-dir build --output-on-failure      # the DSP harness
```

`COPY_PLUGIN_AFTER_BUILD` is on, so the build drops
`The Little Elephant.vst3` into `~/Library/Audio/Plug-Ins/VST3` and
`The Little Elephant.component` into `~/Library/Audio/Plug-Ins/Components`.
Then in Live 11: Preferences → Plug-Ins → Rescan. The AU may need
`auval -v aumu LElp Plni` once, and a restart of Live, before it appears.

For an Xcode project instead: `cmake -B build-xcode -G Xcode`.

A standalone app is built too (`build/plugin/LittleElephant_artefacts/Release/Standalone/`),
useful for quick listening without Live.

## Rendering a setting for Pro-Q

```
./build/tools/le_render --out piloni.wav --car 82.41 --mod 41.2 --index 6 --timbre 2.6 --morph 2 --os 4
./build/tools/le_render --out piloni-1x.wav ... --os 1      # the same, un-oversampled, for A/B
```

Drop the WAV on an audio track, put Pro-Q 4 on it, analyzer at max
resolution, and compare. Everything off the harmonic grid is aliasing.

## Parity harness (tools/parity)

`ctest` also runs `tools/parity/compare.py`: it executes the Electron
Elephant's own worklet DSP under Node (`elephant_render.js`, with a shim
for `AudioWorkletProcessor`) and the port (`le_render`) on identical
settings and compares them numerically — line by line on the harmonic
grid, aliasing off it. Where an exact reference exists it is used instead
of the Electron: the analytic 1/k laws for the plain shapes, a 1.4 MHz
brute-force render of the same equations for open-loop FM, a 4 MHz
simulation for the hard-sync period. Destructive controls: MOD→CAR 0 must
null against any modulator pitch; TIMBRE 0 must leave a pure sine; RING on
must equal RING off × modulator out sample-for-sample at 1×; GLIDE's step
response must hit its time constant.

The Electron files under `tools/parity/reference/` are a comparison
reference only. Nothing in `dsp/` or `plugin/` reads them.

Full current report: `docs/parity-report.txt` (regenerate with
`python3 tools/parity/compare.py --render build/tools/le_render --probe build/tools/le_probe`).
The SEED-voice table at its end is the input to the re-levelling decision in step 5:

```
SEED voices, whole voice (osc → PRE → fold → filter → env), LFOs off, 2 s note at the patch's note, velocity 100
voice    note  Electron rms  port rms   Δ dB         peak E/P
PILONI     40         -41.2     -42.5   -1.3    -14.9/ -13.1
BELL       40         -35.8     -38.4   -2.6    -13.6/ -16.7
WIND       40         -19.4     -21.0   -1.6    -14.5/ -15.1
VOCAL      40         -22.8     -21.0   +1.9    -14.3/ -10.1
BRASS      40         -21.8     -21.6   +0.2    -14.3/ -11.2
ACID       40         -44.2     -45.3   -1.1    -19.0/ -17.4
DRONE      40         -30.5     -35.0   -4.5    -15.1/ -20.7
PLUCK      40         -43.2     -46.0   -2.8    -17.1/ -20.6
WOOD       40         -39.5     -43.0   -3.5    -13.6/ -16.3
ZAP        40         -48.4     -50.2   -1.8    -18.3/ -20.6
SPIRAL     40         -36.0     -40.8   -4.8    -14.6/ -14.1
SSAW       40         -30.4     -31.1   -0.7    -18.5/ -19.3
```

`lin.err` is the worst line's amplitude error as a fraction of the
strongest line, in dB; the pass bar is −36 dB (1.5 %). The Elephant column
is the same measurement for the Electron app against the same reference.

## Measured (tests/test_oscillator.cpp, 44.1 kHz, 4×)

| setting | aliasing, worst spur |
|---|---|
| plain saw or square, 2 kHz | < −95 dB |
| sine carrier 4 kHz, mod 8 kHz, index 2 | < −80 dB (all energy on the 4 kHz grid) |
| saw 2 kHz, 1:1, index 2 | −79.6 dB (−29.6 dB without oversampling) |
| saw 440 Hz, 1:1, index 6, TIMBRE 2.6 — PILONI-class | −64 dB below 20 kHz (−35 dB without) |
| hard sync, sine mod, 1 kHz / 1.73 kHz | −82 dB |

Deep TZFM of a saw is not band-limited at any oversampling (the n-th harmonic
sees index 6n), so the last number is the honest one: −64 dB in the audible
band, and some folded content in the decimator's sacrificial band
21–22 kHz (see `dsp/include/le/Halfband.h`).

CPU: about 7 % of one core for the full 4× voice (2 % at 1×) on a 2024 x86
box; the M4 Max will do better. Ripples' RK4 is most of it.

Latency: 73 samples at 44.1 kHz (1.65 ms), reported to the host.
