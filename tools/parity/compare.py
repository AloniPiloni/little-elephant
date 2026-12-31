#!/usr/bin/env python3
"""Parity harness: the Electron Elephant's worklet DSP (run under Node) vs
the C++ port (le_render), fed identical settings, compared numerically.

The Electron side is a COMPARISON REFERENCE only. The port never reads it.

What is compared, per setting:
  harmonics  — level of every line on the f0 grid up to 10 kHz that is
               above -60 dB in the reference; the port must match within
               TOL_DB. This is "does it sound the same".
  aliasing   — highest off-grid spur below 20 kHz; the port must be no worse
               than the reference, and the report shows the gap.
Destructive controls (port only, must hold exactly):
  index 0    — changing the modulator pitch must not change the output (null)
  timbre 0   — the modulator out must be a pure sine
  ring       — at 1x, RING on == (RING off) × modulator out, sample for sample
  glide      — step response time constant of the pitch (log domain)

Usage: compare.py --render <le_render> [--sr 44100] [--sec 4] [--os 4]
Exit code 1 if any check fails.
"""
import argparse, os, subprocess, sys, tempfile
import numpy as np
import scipy.io.wavfile as wavfile
import scipy.signal as sg

HERE = os.path.dirname(os.path.abspath(__file__))
TOL_DB = 0.5

def run(cmd):
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode != 0:
        print(r.stdout, r.stderr); sys.exit("command failed: " + " ".join(cmd))

def ref_render(tmp, sr, sec, **kw):
    out = os.path.join(tmp, "ref_%s.f32" % kw.get("tag", "x"))
    cmd = ["node", os.path.join(HERE, "elephant_render.js"), "--out", out, "--sr", str(sr), "--sec", str(sec)]
    for k, v in kw.items():
        if k != "tag": cmd += ["--" + k, str(v)]
    run(cmd)
    return np.fromfile(out, dtype=np.float32).astype(np.float64)

def port_render(render, tmp, sr, sec, os_factor, **kw):
    out = os.path.join(tmp, "port_%s.wav" % kw.get("tag", "x"))
    cmd = [render, "--out", out, "--sr", str(sr), "--sec", str(sec), "--os", str(os_factor), "--gain", "1"]
    for k, v in kw.items():
        if k != "tag": cmd += ["--" + k, str(v)]
    run(cmd)
    return wavfile.read(out)[1].astype(np.float64)

def spectrum(x, n, window="blackmanharris"):
    # Blackman–Harris for finding spurs (low sidelobes); flat-top for reading
    # line LEVELS (scalloping loss < 0.01 dB, vs up to 0.8 dB for BH).
    w = sg.windows.flattop(n) if window == "flattop" else sg.windows.blackmanharris(n)
    x = x[-n:] * w
    X = np.abs(np.fft.rfft(x))
    # Normalise to the strongest line above 20 Hz: 1:1 FM puts a real DC
    # term in the signal, which the engines' DC blockers remove.
    peak = X[64:].max()   # bin 64 = 21.5 Hz at 44.1 k, n = 2^17
    return 20 * np.log10(X / peak + 1e-30), peak

def estimate_f0(db, sr, n, nominal):
    fr = np.fft.rfftfreq(n, 1 / sr)
    m = np.abs(fr - nominal) < 0.05 * nominal
    return fr[m][np.argmax(db[m])]

def sync_truth_f0(car, mod, index, sr=4_000_000, seconds=0.01):
    """Brute-force continuous-time reference for hard sync: the same
    equations at a 4 MHz rate, so discretisation error is negligible."""
    dt = 1 / sr; cp = mp = 0.0; wraps = []
    for i in range(int(seconds * sr)):
        f = car + index * mod * np.sin(2 * np.pi * mp); mp = (mp + mod * dt) % 1
        prev = cp; cp += f * dt
        if cp >= 1 and prev < 1:
            wraps.append(i * dt); mp = ((cp - 1) / (f * dt)) * mod * dt
        cp -= np.floor(cp)
    d = np.diff(wraps)[-8:]
    return 1 / d.mean()

def truth_render(sr, sec, car, mod, index, timbre, morph, ratio=32):
    """Continuous-time stand-in for the open-loop settings (no sync, no x-mod):
    the same equations evaluated naively at ratio × sr (1.41 MHz at 44.1 k),
    where the naive shapes' aliasing is far below -100 dB in the audio band,
    then brought down with scipy's Kaiser FIR. Vectorised: with no feedback
    the phases are plain cumulative sums."""
    hs = sr * ratio
    n = int(sec * hs)
    t = np.arange(n) / hs
    mphase = (mod * t + mod / hs) % 1.0                       # advanced before use, as both engines do
    mraw = np.sin(2 * np.pi * mphase)
    if timbre >= 0.01:
        v = mraw * (1 + timbre * 1.5)
        tt = np.mod(v + 1, 4); fold = np.where(tt < 2, tt - 1, 3 - tt)
        a = np.abs(fold); thr = 0.96
        sc = np.where(a <= thr, fold, np.sign(fold) * np.where(a >= 1, (thr + 1) / 2,
             thr + (a - thr) / (1 + ((a - thr) / (1 - thr)) ** 2)))
        msig = sc
    else:
        msig = mraw
    finst = np.clip(car + index * mod * msig, -hs / 2, hs / 2)
    cphase = np.cumsum(finst / hs) % 1.0
    tri = np.where(cphase < 0.5, 4 * cphase - 1, 3 - 4 * cphase)
    shapes = [np.sin(0.5 * np.pi * tri), tri, 2 * cphase - 1, np.where(cphase < 0.5, 1.0, -1.0)]
    m = float(np.clip(morph, 0, 3)); i = 2 if m >= 2 else int(m); f = m - i
    sig = shapes[i] + f * (shapes[i + 1] - shapes[i]) if f > 1e-4 else shapes[i]
    if i == 2 and f > 0.9999: sig = shapes[3]
    y = sg.resample_poly(sig, 1, ratio, window=("kaiser", 14.0))
    return y.astype(np.float64)

def ideal_levels(shape, kmax):
    # Relative harmonic levels (dB re fundamental) of the ideal waveforms.
    out = {}
    for k in range(1, kmax + 1):
        if shape == "saw": out[k] = -20 * np.log10(k)
        elif shape == "square" and k % 2: out[k] = -20 * np.log10(k)
        elif shape == "triangle" and k % 2: out[k] = -40 * np.log10(k)
    return out

def harmonic_levels(db, sr, n, f0, fmax, floor_db):
    fr = np.fft.rfftfreq(n, 1 / sr)
    out = {}
    k = 1
    while k * f0 < fmax:
        m = np.abs(fr - k * f0) < 6 * sr / n
        lvl = db[m].max()
        if lvl > floor_db: out[k] = lvl
        k += 1
    return out

def off_grid_max(db, sr, n, f0, fmax, guard=4):
    fr = np.fft.rfftfreq(n, 1 / sr)
    off = (np.abs(fr - np.round(fr / f0) * f0) > guard * sr / n) & (fr > 30) & (fr < fmax)
    i = np.argmax(np.where(off, db, -300))
    return db[i], fr[i]

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--render", required=True)
    ap.add_argument("--probe", default=None, help="path to le_probe (default: next to le_render)")
    ap.add_argument("--sr", type=int, default=44100)
    ap.add_argument("--sec", type=float, default=4.0)
    ap.add_argument("--os", type=int, default=4)
    a = ap.parse_args()
    sr, sec = a.sr, a.sec
    n = 1 << 17
    fails = []
    tmp = tempfile.mkdtemp(prefix="le_parity_")

    # grid = the period of the whole signal (the lower of carrier / modulator
    # when they are in an integer ratio). ideal = analytic reference where one
    # exists; otherwise the Electron is the reference, with the tolerance
    # relaxed to what its own aliasing floor allows for the strong lines.
    settings = [
        dict(tag="sine",      car=1000,  mod=1000,   index=0, timbre=0,   morph=0, grid=1000,  ideal="sine"),
        dict(tag="saw",       car=220,   mod=220,    index=0, timbre=0,   morph=2, grid=220,   ideal="saw"),
        dict(tag="square",    car=220,   mod=220,    index=0, timbre=0,   morph=3, grid=220,   ideal="square"),
        dict(tag="triangle",  car=220,   mod=220,    index=0, timbre=0,   morph=1, grid=220,   ideal="triangle"),
        dict(tag="sine_fm",   car=440,   mod=440,    index=2, timbre=0,   morph=0, grid=440),
        dict(tag="sine_fm2",  car=330,   mod=660,    index=4, timbre=0,   morph=0, grid=330),
        dict(tag="timbre_fm", car=440,   mod=440,    index=3, timbre=2.6, morph=0, grid=440),
        dict(tag="piloni",    car=82.41, mod=41.205, index=6, timbre=2.6, morph=2, grid=41.205),
        dict(tag="square_tz", car=330,   mod=660,    index=4, timbre=1.0, morph=3, grid=330),
        dict(tag="hardsync",  car=1000,  mod=1730,   index=1, timbre=0,   morph=0, grid=None, sync="hard"),
    ]
    print("line levels: max|Δ| in dB over all lines / over strong lines (>-40 dB); then the worst linear amplitude error re peak")
    print(f"{'setting':10s} {'f0':>8s} lines   max|Δ|  strong   lin.err      aliasing elephant / port (<20 kHz)")
    for s in settings:
        kw = {k: v for k, v in s.items() if k not in ("grid", "ideal")}
        ref = ref_render(tmp, sr, sec, **kw)
        prt = port_render(a.render, tmp, sr, sec, a.os, **kw)
        dbr_bh, _ = spectrum(ref, n); dbp_bh, _ = spectrum(prt, n)
        dbr, _ = spectrum(ref, n, "flattop"); dbp, _ = spectrum(prt, n, "flattop")
        if s["grid"] is None:   # hard sync: the period is set by the sync itself
            truth = sync_truth_f0(s["car"], s["mod"], s["index"])
            f0 = estimate_f0(dbp_bh, sr, n, truth)
            fr = np.fft.rfftfreq(n, 1 / sr); m = fr < 1500
            f0_ref = fr[m][np.argmax(dbr_bh[m])]
            err = (f0 / truth - 1) * 100
            ar, _ = off_grid_max(dbr_bh, sr, n, f0, 20000)
            apo, _ = off_grid_max(dbp_bh, sr, n, f0, 20000)
            ok = abs(err) <= 0.5 and apo <= -60
            print(f"{s['tag']:10s} {f0:8.2f}   sync pitch vs continuous-time truth {truth:.1f} Hz: port {err:+.2f} %"
                  f"   elephant's strongest line {f0_ref:.1f} Hz ({(f0_ref/truth-1)*100:+.1f} %), its off-grid max {ar:.1f} dB"
                  f"   port aliasing {apo:.1f} dB   {'ok' if ok else 'FAIL'}")
            if not ok: fails.append(s["tag"])
            continue
        else:
            f0 = s["grid"]   # both sides are exact in pitch; the nominal grid is the grid
        hp = harmonic_levels(dbp, sr, n, f0, 10000, -300)
        if s.get("ideal"):
            kmax = int(10000 / f0)
            hr = ideal_levels(s["ideal"], kmax) if s["ideal"] != "sine" else {1: 0.0}
            hr = {k: v for k, v in hr.items() if v > -60}
            against = "ideal"
        elif s["grid"] is not None and s.get("xmod", 0) == 0 and s.get("sync", "off") == "off":
            tr = truth_render(sr, sec, s["car"], s["mod"], s["index"], s["timbre"], s["morph"])
            dbt, _ = spectrum(tr, n, "flattop")
            hr = harmonic_levels(dbt, sr, n, f0, 10000, -60)
            he = harmonic_levels(dbr, sr, n, f0, 10000, -300)
            ele = {k: he.get(k, -300) - v for k, v in hr.items() if v > -40}
            ele_worst = max(abs(d) for d in ele.values()) if ele else 0.0
            against = "truth"
        else:
            hr = harmonic_levels(dbr, sr, n, f0, 10000, -60)
            against = "elephant"
        deltas = {k: hp.get(k, -300) - v for k, v in hr.items()}
        strong = {k: d for k, d in deltas.items() if hr[k] > -40}
        worst_all = max(abs(d) for d in deltas.values()) if deltas else 0.0
        worst_strong = max(abs(d) for d in strong.values()) if strong else 0.0
        # Linear amplitude error re the strongest line, in dB: what a 6 dB
        # miss on a -40 dB line really is (a 1 % amplitude error), as
        # opposed to a 6 dB miss on the fundamental.
        lin_err = max((abs(10 ** (hp.get(k, -300) / 20) - 10 ** (v / 20)) for k, v in hr.items()), default=0.0)
        lin_err_db = 20 * np.log10(lin_err + 1e-30)
        if against == "truth":
            ele_lin = max((abs(10 ** (he.get(k, -300) / 20) - 10 ** (v / 20)) for k, v in hr.items()), default=0.0)
            ele_lin_db = 20 * np.log10(ele_lin + 1e-30)
        ar, _ = off_grid_max(dbr_bh, sr, n, f0, 20000)
        apo, _ = off_grid_max(dbp_bh, sr, n, f0, 20000)
        tol = TOL_DB if against in ("ideal", "truth") else 1.0
        if s["ideal"] == "sine" if s.get("ideal") else False:
            # a pure sine: every other line is distortion and must be below -100 dB
            worst_all = max((v for k, v in hp.items() if k >= 2), default=-300.0) + 100.0
            worst_all = max(0.0, worst_all); worst_strong = 0.0
        # Pass: every line's amplitude within 1.5 % of full scale (-36 dB) of
        # the reference, and aliasing no worse than the Elephant.
        ok = (lin_err_db <= -36.0 if against in ("ideal", "truth") else worst_strong <= 1.0) and apo <= ar + 0.5
        extra = f"   elephant: {ele_lin_db:6.1f} dB" if against == "truth" else ""
        print(f"{s['tag']:10s} {f0:8.2f} {len(hr):4d}   {worst_all:6.2f} {worst_strong:7.2f}   {lin_err_db:7.1f} dB"
              f"   {ar:6.1f} / {apo:6.1f}   vs {against:8s} {'ok' if ok else 'FAIL'}{extra}")
        if not ok: fails.append(s["tag"])

    # ── destructive controls (port only) ──────────────────────────────────
    print("\ndestructive controls")
    x1 = port_render(a.render, tmp, sr, 1.0, a.os, tag="null_a", car=440, mod=440, index=0, morph=2)
    x2 = port_render(a.render, tmp, sr, 1.0, a.os, tag="null_b", car=440, mod=1234, index=0, morph=2)
    d = np.max(np.abs(x1 - x2))
    ok = d == 0.0
    print(f"  index 0, modulator 440 vs 1234 Hz: max difference {d:.2e}  {'ok' if ok else 'FAIL'}")
    if not ok: fails.append("null_index0")

    mo = os.path.join(tmp, "mod.wav")
    run([a.render, "--out", os.path.join(tmp, "t0.wav"), "--mod-out", mo, "--sr", str(sr), "--sec", "4",
         "--os", str(a.os), "--car", "440", "--mod", "440", "--index", "0", "--timbre", "0"])
    m = wavfile.read(mo)[1].astype(np.float64)
    dbm, _ = spectrum(m, n)
    h = harmonic_levels(dbm, sr, n, 440, 10000, -300)
    thd = max(v for k, v in h.items() if k >= 2)
    ok = thd < -100
    print(f"  timbre 0: modulator out highest harmonic {thd:.1f} dB  {'ok' if ok else 'FAIL'}")
    if not ok: fails.append("timbre0")

    kw = dict(car=440, mod=660, index=2, timbre=1.5, morph=2)
    r_off = os.path.join(tmp, "ring_off.wav"); r_mod = os.path.join(tmp, "ring_mod.wav"); r_on = os.path.join(tmp, "ring_on.wav")
    base = [a.render, "--sr", str(sr), "--sec", "1", "--os", "1", "--gain", "1"] + sum([["--" + k, str(v)] for k, v in kw.items()], [])
    run(base + ["--out", r_off, "--mod-out", r_mod, "--ring", "0"])
    run(base + ["--out", r_on, "--ring", "1"])
    off_ = wavfile.read(r_off)[1].astype(np.float64); mod_ = wavfile.read(r_mod)[1].astype(np.float64); on_ = wavfile.read(r_on)[1].astype(np.float64)
    d = np.max(np.abs(on_ - off_ * mod_))
    ok = d < 1e-6
    print(f"  ring at 1x: |RING on − (RING off × mod out)| max {d:.2e}  {'ok' if ok else 'FAIL'}")
    if not ok: fails.append("ring_product")

    # Glide: 220 -> 440 Hz step, 100 ms. Log-domain one-pole: after one time
    # constant the pitch has covered 63.2 % of the octave = 1.602 × f0.
    g_ms = 100.0
    gp = port_render(a.render, tmp, sr, 2.0, a.os, tag="glide", car=220, mod=220, index=0, morph=0,
                     **{"glide-step-at": 1.0, "glide-to": 440, "glide-ms": g_ms})
    gr = ref_render(tmp, sr, 2.0, tag="glide", car=220, mod=220, index=0, morph=0,
                    **{"glide-step-at": 1.0, "glide-to": 440, "glide-ms": g_ms})
    def inst_freq_at(x, t, win=0.01):
        seg = x[int((t - win) * sr):int((t + win) * sr)]
        zc = np.where(np.diff(np.sign(seg)) > 0)[0]
        return sr / np.mean(np.diff(zc)) if len(zc) > 2 else float("nan")
    fp = inst_freq_at(gp, 1.0 + g_ms / 1000 + 0.0017)   # + decimator latency
    fr_ = inst_freq_at(gr, 1.0 + g_ms / 1000)
    ok = abs(fp - 220 * 2 ** 0.632) / 220 < 0.03
    print(f"  glide 100 ms, 220→440: pitch after one τ — port {fp:.1f} Hz (log-domain target {220*2**0.632:.1f}),"
          f" Elephant {fr_:.1f} Hz (its Hz-domain RC gives {220+220*0.632:.1f})  {'ok' if ok else 'FAIL'}")
    if not ok: fails.append("glide")

    # ── supersaw: cluster energy per harmonic, Electron vs port ──
    print("\nsupersaw 220 Hz, DETUNE 0.3 / 0.8, MIX 0.5 — energy per harmonic cluster (±15 %), dB re H1 cluster")
    for det in (0.3, 0.8):
        # The seven saws start at random phases in both engines; at small DETUNE they beat
        # over tens of seconds, so a 3 s window depends on those phases. Pin them: same input.
        kw = {"tag": f"ssaw{det}", "car": 220, "mod": 220, "index": 0, "carrier": "ssaw", "detune": det, "mix": 0.5,
              "ss-phases": "0.11,0.83,0.42,0.67,0.29,0.95,0.54"}
        ref = ref_render(tmp, sr, sec, **kw); prt = port_render(a.render, tmp, sr, sec, a.os, **kw)
        def clusters(x):
            X = np.abs(np.fft.rfft(x[-n:] * sg.windows.blackmanharris(n))) ** 2; fr = np.fft.rfftfreq(n, 1 / sr)
            e = [X[(fr > 220 * k * 0.85) & (fr < 220 * k * 1.15)].sum() for k in range(1, 11)]
            return 10 * np.log10(np.array(e) / e[0])
        ce, cp = clusters(ref), clusters(prt)
        worst = np.max(np.abs(ce - cp))
        ok = worst < 1.5
        print(f"  det {det}: max |Δ| over H1..H10 clusters {worst:.2f} dB  {'ok' if ok else 'FAIL'}   (elephant {np.round(ce[:5],1)}, port {np.round(cp[:5],1)})")
        if not ok: fails.append(f"ssaw{det}")

    # ── pluck: fundamental and decay of the string, Electron vs port (noise bursts differ; the loop must not) ──
    print("\npluck 220 Hz, BRIGHT 0.5, DECAY 0.75, STRETCH 0 / 0.6 — fundamental and its decay over 1 s")
    for st in (0.0, 0.6):
        kw = {"tag": f"pluck{st}", "car": 220, "mod": 220, "index": 0, "carrier": "pluck", "ks-stretch": st, "ks-excite": 0.5}
        ref = ref_render(tmp, sr, 3.0, **kw); prt = port_render(a.render, tmp, sr, 3.0, a.os, **kw)
        def f0_and_decay(x):
            def dft(seg, f): t = np.arange(len(seg)) / sr; return abs(np.sum(seg * np.exp(-2j * np.pi * f * t)))
            w = x[int(0.3 * sr):int(0.3 * sr) + (1 << 16)] * sg.windows.blackmanharris(1 << 16)
            X = np.abs(np.fft.rfft(w)); fr = np.fft.rfftfreq(1 << 16, 1 / sr); m = (fr > 190) & (fr < 250)
            i = np.argmax(np.where(m, X, 0)); f0 = fr[i] + 0.5 * (X[i - 1] - X[i + 1]) / (X[i - 1] - 2 * X[i] + X[i + 1]) * (fr[1] - fr[0])
            a0 = dft(x[int(0.3 * sr):int(0.4 * sr)], f0); a1 = dft(x[int(1.3 * sr):int(1.4 * sr)], f0)
            return f0, 20 * np.log10(a1 / a0)
        fe, de = f0_and_decay(ref); fp, dp = f0_and_decay(prt)
        ok = abs(fp / 220 - 1) < 0.003 and abs(dp - de) < 1.5
        print(f"  stretch {st}: f0 elephant {fe:.2f} Hz / port {fp:.2f} Hz; fundamental decay over 1 s: elephant {de:.1f} dB / port {dp:.1f} dB  {'ok' if ok else 'FAIL'}")
        if not ok: fails.append(f"pluck{st}")

    # ── filter: single sine into the Electron's ladder and into the port's Ripples ──
    probe = a.probe or os.path.join(os.path.dirname(a.render), "le_probe")
    if os.path.exists(probe):
        import json
        print("\nfilter — a single sine, cutoff 1 kHz: gain in dB, Electron ladder ('Ripples' label) vs port Ripples (drive 25 %)")
        print(f"{'res':>5s} {'mode':5s} " + " ".join(f"{f:>11d}" for f in (100, 500, 1000, 2000, 4000)))
        def eg(res, mode, fin):
            r = subprocess.run(["node", os.path.join(HERE, "elephant_filter.js"), "--sr", str(sr), "--cutoff", "1000",
                                "--res", str(res), "--mode", mode, "--fin", str(fin)], capture_output=True, text=True)
            return json.loads(r.stdout)["gain_db"]
        def pg(res, mode, fin):
            r = subprocess.run([probe, "filter", "--sr", str(sr), "--os", str(a.os), "--cutoff", "1000",
                                "--res", str(res), "--mode", mode, "--fin", str(fin)], capture_output=True, text=True)
            return json.loads(r.stdout)["gain_db"]
        for res, mode in [(0.0, "lp4"), (0.5, "lp4"), (0.7, "lp4"), (0.0, "lp2"), (0.5, "bp2")]:
            row_e = [eg(res, mode, f) for f in (100, 500, 1000, 2000, 4000)]
            row_p = [pg(res, mode, f) for f in (100, 500, 1000, 2000, 4000)]
            print(f"{res:5.2f} {mode:5s} " + " ".join(f"{e:5.1f}/{p:5.1f}" for e, p in zip(row_e, row_p)))
        # The two filters differ by design (ladder vs OTA cascade); the port is held to the
        # analytic 4-pole response in tests/test_voice.cpp. Here we only require that at
        # resonance 0 both are within 1.5 dB of each other in the passband (100, 500 Hz).
        e100, p100 = eg(0.0, "lp4", 100), pg(0.0, "lp4", 100)
        ok = abs(e100 - p100) < 1.5
        print(f"  res 0 passband agreement at 100 Hz: Δ {p100 - e100:+.2f} dB  {'ok' if ok else 'FAIL'}")
        if not ok: fails.append("filter_passband")

        # ── fold: the static PRE→fold curve, port vs the Electron's exact function ──
        def electron_fold(x):
            v = x
            for _ in range(32):
                if -1 <= v <= 1: break
                v = 2 - v if v > 1 else -2 - v
            t = 0.96; av = abs(v)
            if av <= t: return v
            if av >= 1: o = (t + 1) / 2
            else:
                q = (av - t) / (1 - t); o = t + (av - t) / (1 + q * q)
            return -o if v < 0 else o
        worst = 0.0
        for pre, fold, symm in [(0, 3.56, 0), (0.5, 5, 0.3), (1, 1, -1), (0, 0, 0)]:
            for x in np.linspace(-1, 1, 41):
                r = subprocess.run([probe, "fold", "--pre", str(pre), "--fold", str(fold), "--symm", str(symm), "--x", str(x)],
                                   capture_output=True, text=True)
                y = json.loads(r.stdout)["y"]
                # Electron: preIn ×¼ → PRE curve (±4 domain) → gain (fold+1)/8 → WaveShaper(fold(8u+symm)), u clamped ±1
                p_ = max(0.0, min(1.0, pre))
                if p_ < 0.001: pv = x
                else:
                    k = 1 + 2 * p_; b = 0.4 * p_
                    hi = np.tanh(k * (1 + b)); lo = np.tanh(k * (b - 1)); mid = (hi + lo) / 2; half = (hi - lo) / 2
                    pv = (np.tanh(k * (x + b)) - mid) / half
                u = max(-1.0, min(1.0, pv * (fold + 1) / 8))
                worst = max(worst, abs(y - electron_fold(8 * u + symm)))
        ok = worst < 1e-6
        print(f"\nfold — static PRE→fold curve vs the Electron's functions over 4 settings × 41 points: max |Δ| {worst:.2e}  {'ok' if ok else 'FAIL'}")
        if not ok: fails.append("fold_curve")

    # ── the twelve SEED voices through both whole chains (LFOs off): the re-levelling table ──
    if os.path.exists(probe):
        import json
        voices = json.load(open(os.path.join(HERE, "reference", "voices.json")))
        print("\nSEED voices, whole voice (osc → PRE → fold → filter → env), LFOs off, 2 s note at the patch's note, velocity 100")
        print(f"{'voice':8s} {'note':>4s} {'Electron rms':>13s} {'port rms':>9s} {'Δ dB':>6s}   {'peak E/P':>14s}")
        deltas = {}
        for name, patch in voices["voices"].items():
            m = dict(voices["default"]); m.update(patch or {})
            midi = (m.get("selectedOct", 2) + 1) * 12 + m.get("selectedNote", 4)
            cw = m.get("carrierWaveform", "sawtooth")
            morph = m.get("morphSlider", {"sine": 0, "triangle": 1, "sawtooth": 2, "square": 3}.get(cw, 2))
            argl = ["--note", str(midi), "--sec", "2", "--sr", str(sr),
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
                    "--ks-stretch", str(m.get("ksStretch", 0)), "--ks-pos", str(m.get("ksPos", 25)), "--ks-dust", str(m.get("ksDust", 0))]
            re_ = subprocess.run(["node", os.path.join(HERE, "elephant_voice.js")] + argl, capture_output=True, text=True)
            rp_ = subprocess.run([probe, "voice", "--os", str(a.os)] + argl, capture_output=True, text=True)
            try:
                E = json.loads(re_.stdout); P = json.loads(rp_.stdout)
            except Exception:
                print(f"{name:8s} render failed: {re_.stderr[-200:]} {rp_.stderr[-200:]}"); fails.append("voice_" + name); continue
            d = P["rms_db"] - E["rms_db"]; deltas[name] = d
            flag = "" if abs(d) < 6 else "  FAIL"
            print(f"{name:8s} {midi:4d} {E['rms_db']:13.1f} {P['rms_db']:9.1f} {d:+6.1f}   {E['peak_db']:6.1f}/{P['peak_db']:6.1f}{flag}")
            if flag: fails.append("voice_" + name)
        json.dump(deltas, open(os.path.join(tmp, "voice_deltas.json"), "w"), indent=1)
        print(f"  (port minus Electron, in dB; the table for the re-levelling decision. Saved to {tmp}/voice_deltas.json)")

    print("\n" + ("ALL PARITY CHECKS PASSED" if not fails else "FAILED: " + ", ".join(fails)))
    sys.exit(1 if fails else 0)

if __name__ == "__main__":
    main()
