#!/usr/bin/env python3
"""How much does each SEED voice change between oversampling settings?

Renders the twelve voices (LFOs off, 2 s note) at 4x, 8x and 16x and reports, per voice,
the spectral difference from the 16x render over 20 Hz..20 kHz, in dB relative to the
voice's own level. What differs between rates is almost entirely aliasing, so a lower
number means a cleaner render. (The 16x render is the yardstick, not a perfect reference:
the 8x column shows how far apart the two finest settings still are.)

    python3 tools/quality/voices_os.py --probe build/tools/le_probe
"""
import argparse, json, os, subprocess, sys, tempfile
import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))

def voice_args(m, sr):
    midi = (m.get("selectedOct", 2) + 1) * 12 + m.get("selectedNote", 4)
    cw = m.get("carrierWaveform", "sawtooth")
    morph = m.get("morphSlider", {"sine": 0, "triangle": 1, "sawtooth": 2, "square": 3}.get(cw, 2))
    return ["--note", str(midi), "--sec", "2", "--sr", str(sr),
            "--carrier", "ssaw" if cw == "supersaw" else "pluck" if cw == "pluck" else "morph", "--morph", str(morph),
            "--fm", str(m.get("fmIndex", 0)), "--xmod", str(m.get("xmIndex", 0)), "--timbre", str(m.get("modShape", 0)),
            "--sync", m.get("syncMode", "off"), "--ring", "1" if m.get("ringMod") else "0",
            "--mod-mode", {"stepped": "sync", "smooth": "free", "root": "root"}.get(m.get("faderMode", "stepped"), "sync"),
            "--mod-oct", str(m.get("octFader", -1)), "--mod-root", str((m.get("modRootOct", 1) + 1) * 12 + m.get("modRootNote", 4)),
            "--glide", str(m.get("glideMs", 0)),
            "--pre", str(m.get("foldPre", 0)), "--fold", str(m.get("foldSlider", 0)), "--symm", str(m.get("foldSymm", 0)),
            "--fb", str(m.get("foldFeedback", 0)), "--cutoff", str(m.get("filterCutoff", 100)), "--res", str(m.get("filterReso", 0)),
            "--filter", m.get("filterMode", "lp4"), "--fenv", str(m.get("filterEnvAmt", 0)), "--fenv-dec", str(m.get("filterEnvDec", 300)),
            "--env", m.get("envMode", "decay"), "--time", str(m.get("strikeDecay", 400)), "--grav", str(m.get("bounceGravity", 40)),
            "--coeff", str(m.get("bounceCoeff", 70)), "--attack", str(m.get("adsrAttack", 2)), "--sustain", str(m.get("adsrSustain", 60)),
            "--release", str(m.get("adsrRelease", 400)), "--penv", str(m.get("pitchEnvAmt", 0)), "--penv-dec", str(m.get("pitchEnvDecay", 60)),
            "--vel-fm", str(m.get("velFmDepth", 0)), "--vel-cut", str(m.get("velCutDepth", 0)), "--key-cut", str(m.get("keyCutDepth", 0)),
            "--master", str(m.get("masterGain", 80)), "--detune", str(m.get("detuneSlider", 0.3)), "--mix", str(m.get("sawMixSlider", 0.5)),
            "--ks-bright", str(m.get("ksBright", 50)), "--ks-decay", str(m.get("ksDamp", 75)), "--ks-excite", str(m.get("ksExcite", 50)),
            "--ks-stretch", str(m.get("ksStretch", 0)), "--ks-pos", str(m.get("ksPos", 25)), "--ks-dust", str(m.get("ksDust", 0)),
            "--vel", "100"]

def spectrum(path, sr):
    x = np.fromfile(path, dtype=np.float32).astype(np.float64)   # le_probe --out writes raw 32-bit floats
    X = np.abs(np.fft.rfft(x * np.hanning(len(x))))
    f = np.fft.rfftfreq(len(x), 1.0 / sr)
    return f, X

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--probe", required=True)
    ap.add_argument("--sr", type=int, default=44100)
    a = ap.parse_args()
    voices = json.load(open(os.path.join(HERE, "..", "parity", "reference", "voices.json")))
    tmp = tempfile.mkdtemp(prefix="le_quality_")
    print(f"{'voice':8s} {'4x vs 16x':>10s} {'8x vs 16x':>10s}   {'tone 4x':>8s} {'tone 8x':>8s}   (first two: fine-detail difference in dB re the voice's level; last two: largest third-octave band change in dB)")
    rows = {}
    for name, patch in voices["voices"].items():
        m = dict(voices["default"]); m.update(patch or {})
        spec = {}
        for os_ in (4, 8, 16):
            out = os.path.join(tmp, f"{name}_{os_}.f32")
            subprocess.run([a.probe, "voice", "--os", str(os_), "--out", out] + voice_args(m, a.sr), check=True, capture_output=True)
            spec[os_] = spectrum(out, a.sr)
        f, ref = spec[16]; band = (f >= 20) & (f <= 20000); e = np.sum(ref[band] ** 2) + 1e-30
        d = {o: 10 * np.log10(np.sum((spec[o][1][band] - ref[band]) ** 2) / e + 1e-30) for o in (4, 8)}
        # Third-octave band levels: does the TONE change with the setting? (A feedback or
        # high-resonance voice is chaotic: its fine detail differs between any two renders
        # while the band levels, which are what the ear follows, stay put.)
        edges = 20.0 * 2 ** (np.arange(0, 31) / 3.0)
        def bands(X): return np.array([10 * np.log10(np.sum(X[(f >= lo) & (f < hi)] ** 2) + 1e-30) for lo, hi in zip(edges[:-1], edges[1:])])
        b16 = bands(ref); loud = b16 > b16.max() - 40
        t = {o: float(np.max(np.abs(bands(spec[o][1]) - b16)[loud])) for o in (4, 8)}
        rows[name] = {"detail": d, "tone": t}
        print(f"{name:8s} {d[4]:10.1f} {d[8]:10.1f}   {t[4]:8.2f} {t[8]:8.2f}")
    json.dump(rows, sys.stdout if False else open(os.path.join(tmp, "voices_os.json"), "w"), indent=1)

if __name__ == "__main__":
    main()
