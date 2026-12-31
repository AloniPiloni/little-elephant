class LittleElephantOscillator extends AudioWorkletProcessor {
  constructor() {
    super();
    // ── Carrier ──────────────────────────────────────────────────────────────
    this._cPhase      = 0;
    this._cFreq       = 82.41;
    this._cTarget     = 82.41;
    this._glideMs     = 0;
    this._waveform    = 'sine';
    this._morph       = 0.0;   // 0=SIN 1=TRI 2=SAW 3=SQR
    this._detune      = 0.3;
    this._sawMixAmt   = 0.5;
    this._sawPhases   = new Float32Array(7);
    // Szabo (2010) measured JP-8000 detune: relative FREQUENCY offsets at full DETUNE (not semitones)
    this._detuneBase  = [-0.11002313, -0.06288439, -0.01952356, 0.0, 0.01991221, 0.06216538, 0.10745242];
    this._ssHp = { f: -1, b0: 1, b1: 0, b2: 0, a1: 0, a2: 0, x1: 0, x2: 0, y1: 0, y2: 0 };
    for (let i=0;i<7;i++) this._sawPhases[i] = Math.random();
    this._pitchEnvCoeff = 1.0;

    // ── Modulator ─────────────────────────────────────────────────────────────
    this._mPhase   = 0;
    this._mFreq    = 82.41;
    this._mTarget  = 82.41;
    this._fmIndex  = 0;
    this._fmBoost  = 0;   // per-strike velocity boost, added on top of fmIndex
    // ── Audio-rate LFOs (computed here every sample; the UI only displays them) ──
    this._lfoCfg   = null;            // { lfos: [{shape, rate, polarity, depth…}×2], phaseOffset }
    this._lfoPh    = [0, 0];
    this._lfoRand  = [{ val: 0, target: Math.random() * 2 - 1, prevPhase: 0 },
                      { val: 0, target: Math.random() * 2 - 1, prevPhase: 0 }];
    this._lfoV     = [0, 0];          // latest raw LFO values (−1…+1)
    this._lfoUiCtr = 0;
    this._ksPosLfo = 0;               // LFO offset for pluck position (applied at each pluck)
    // Knob settings (bases) — the LFO adds to these; the knobs never move
    this._b = { fmIndex: 0, xmod: 0, modShape: 0, morph: 0, ksStretch: 0, ksPos: 0.25,
                fold: 0, foldFb: 0, oct: 0, octMin: -2, octMax: 4, faderMode: 'stepped', delay: 0.375 };
    this._xmodAmt  = 0;
    this._modShape = 0;
    this._prevCar  = 0;

    // ── Sync ──────────────────────────────────────────────────────────────────
    this._syncMode = 'off';
    this._ringMod  = false;

    // ── DC blocker (one-pole highpass, ~5Hz — Buchla 259 output coupling) ─────
    this._dcX = 0;
    this._dcY = 0;

    // ── Plucked string (Karplus-Strong family, structured like the Mutable Instruments Rings
    //    string: delay line + long dispersion allpass + loop lowpass + RT60 loop gain) ─────────
    // 4096-sample buffer: lowest note ≈ 11.7 Hz at 48 kHz
    this._ksBuf     = new Float32Array(4096);
    this._ksBufLen  = 4096;
    this._ksWrPtr   = 0;
    this._ksN       = 100;    // integer delay length
    this._ksFrac    = 0;      // fractional delay (0-1)
    this._ksLoopSt  = 0;      // one-pole loop lowpass state
    this._ksGain    = 0.999;  // loop gain per pass, set from DECAY (RT60) in ksRetune
    this._ksBright  = 0.5;    // loop lowpass coefficient (1 = no damping of highs)
    this._ksDamp    = 0.75;   // DECAY knob, Rings DAMPING curve (higher = longer ring)
    this._ksExcite  = 0.5;    // excitation: 0=sine, 0.5=soft noise, 1=white noise
    this._ksActive   = false;
    this._ksStretch  = 0;       // dispersion amount 0…1 (Rings STRUCTURE above its centre)
    this._ksPos      = 0.25;    // pluck position (0-0.5)
    this._ksDust     = 0;       // continuous excitation density (0=off, 1=max)
    this._ksAp      = new Float32Array(4096);   // long dispersion allpass (Rings 'stretch_')
    this._ksApW     = 0;
    this._ksApD     = 0;      // allpass length in samples (fractional; 0 = bypassed)
    this._ksApG     = 0;      // allpass gain
    this._ksDcX = 0; this._ksDcY = 0;   // in-loop DC blocker state
    this._ksDcR = 1 - 3 / sampleRate;   // ≈ 0.5 Hz (Plaits uses 3 Hz; that pulls low notes' overtones flat)
    this._ksExF     = { lp: 0, bp: 0, g: 0, r: 2, h: 1 };   // exciter lowpass (stmlib SVF) for DUST

    // ── Cached coefficients (avoid recomputing exp() every buffer) ────────────
    this._glideCoeff = 1.0;
    this._glideCache = -1; // last glideMs value cached

    // Messages carrying 'at' (audio time) are queued and applied on that exact sample;
    // everything else applies immediately, as before.
    this._q = [];
    this.port.onmessage = (e) => {
      const d = e.data;
      if (d && d.at !== undefined && d.at > currentTime) {
        let k = this._q.length;                       // keep time order, stable for equal times
        while (k > 0 && this._q[k - 1].at > d.at) k--;
        this._q.splice(k, 0, d);
      } else this.handle(e);
    };
    this.handle = (e) => {
      if (e.data.cFreq      !== undefined) this._cTarget      = e.data.cFreq;
      if (e.data.mFreq      !== undefined) this._mTarget      = e.data.mFreq;
      if (e.data.waveform   !== undefined) this._waveform     = e.data.waveform;
      if (e.data.glideMs    !== undefined) { this._glideMs = e.data.glideMs; this._glideCache = -1; }
      if (e.data.detune     !== undefined) this._detune       = e.data.detune;
      if (e.data.sawMix     !== undefined) this._sawMixAmt    = e.data.sawMix;
      if (e.data.fmIndex    !== undefined) this._b.fmIndex = this._fmIndex = e.data.fmIndex;
      if (e.data.fmBoost    !== undefined) this._fmBoost      = e.data.fmBoost;
      // only the envelope this end belongs to (a newer strike's envelope keeps running)
      if (e.data.pitchEnvEnd && (e.data.id === undefined || e.data.id === this._penvId)) this._pitchEnvCoeff = 1.0;
      if (e.data.xmodAmt    !== undefined) this._b.xmod     = this._xmodAmt  = e.data.xmodAmt;
      if (e.data.modShape   !== undefined) this._b.modShape = this._modShape = e.data.modShape;
      if (e.data.syncMode   !== undefined) this._syncMode     = e.data.syncMode;
      if (e.data.ringMod    !== undefined) this._ringMod     = e.data.ringMod;
      if (e.data.morph     !== undefined) this._b.morph = this._morph = Math.max(0, Math.min(3, e.data.morph));
      if (e.data.ksBright   !== undefined) this._ksBright    = Math.max(0.05, Math.min(0.999, e.data.ksBright));
      if (e.data.ksDamp     !== undefined) this._ksDamp      = Math.max(0, Math.min(1, e.data.ksDamp));
      if (e.data.ksStretch  !== undefined) this._b.ksStretch = this._ksStretch = Math.max(0, Math.min(1, e.data.ksStretch));
      if (e.data.ksPos      !== undefined) this._b.ksPos     = this._ksPos     = e.data.ksPos;
      if (e.data.lfoCfg     !== undefined) this._lfoCfg = e.data.lfoCfg;
      if (e.data.bases      !== undefined) Object.assign(this._b, e.data.bases);
      if (e.data.lfoReset)                 { this._lfoPh = [0, 0]; }
      if (e.data.lfoSH !== undefined) {    // Euclidean S&H: snap the random shapes on a pulse
        e.data.lfoSH.forEach((on, i) => { if (on) { const r = this._lfoRand[i]; r.val = r.target; r.target = Math.random() * 2 - 1; } });
      }
      if (e.data.ksDust !== undefined) {
        this._ksDust = e.data.ksDust;
        // Auto-trigger string if dust is turned on and string is silent
        if (this._ksDust > 0 && !this._ksActive && this._cFreq > 0) {
          this.triggerKS(this._cFreq, this._ksBright, 0.45, this._ksStretch, this._ksPos);
        }
      }
      if (e.data.ksExcite   !== undefined) this._ksExcite    = e.data.ksExcite;
      if (e.data.ksPluck    !== undefined) this.triggerKS(e.data.ksPluck.freq, e.data.ksPluck.bright, e.data.ksPluck.excite, e.data.ksPluck.stretch, e.data.ksPluck.pos);
      if (e.data.pitchEnv   !== undefined) {
        this._penvId        = e.data.pitchEnv.id;
        this._cFreq         = e.data.pitchEnv.startFreq;
        this._cTarget       = e.data.pitchEnv.targetFreq;
        this._pitchEnvCoeff = e.data.pitchEnv.decayCoeff;
      }
      if (e.data.retrig === true) {
        this._cPhase = 0;
        this._mPhase = 0;
        // (supersaw phases stay free-running on RETRIG, as on the JP-8000 — zeroing them is phasey)
        this._prevCar = 0;
        if (this._waveform === 'pluck') this.triggerKS(this._cTarget, this._ksBright, this._ksExcite, this._ksStretch, this._ksPos);
      }
    };
  }

  polyBlep(phase, dt) {
    if (phase < dt) { const t=phase/dt; return t+t-t*t-1.0; }
    if (phase > 1.0-dt) { const t=(phase-1.0)/dt; return t*t+t+t+1.0; }
    return 0.0;
  }

  sawSample(phase, dt) {
    let s = 2.0*phase - 1.0;
    s -= this.polyBlep(phase, Math.abs(dt));
    return s;
  }

  // ── Plucked string: tuning, loss and dispersion ─────────────────────────
  // Loop = main delay (N + frac, linear interpolation) → long allpass (STRETCH) → one-pole
  // lowpass (BRIGHT) → loop gain (DECAY). The allpass and lowpass each add phase delay at the
  // fundamental; that exact amount is taken off the main delay so the note stays in tune
  // (Rings itself does not compensate the allpass, so its pitch drifts sharp as STRUCTURE rises).
  // Re-run whenever pitch or a string knob changes, so bends and knob moves stay in tune.
  ksRetune(freq) {
    const SR = sampleRate;
    const f  = Math.max(20, Math.min(freq, SR * 0.45));
    const b  = this._ksBright, d = this._ksStretch, dm = this._ksDamp;
    if (f === this._ksTF && b === this._ksTB && d === this._ksTC && dm === this._ksTD) return;
    this._ksTF = f; this._ksTB = b; this._ksTC = d; this._ksTD = dm;
    const P = SR / f;                                  // period in samples
    const w = 2 * Math.PI * f / SR, sw = Math.sin(w), cw = Math.cos(w);

    // DECAY → loop gain, Rings string.cc: lf = d(2−d); RT60 = 0.07 s · 2^(8·lf);
    // gain per pass = 2^(−10·period/RT60) (−60 dB after RT60). Above 95 % it crossfades to infinite.
    const lf   = dm * (2 - dm);
    const rt60 = 0.07 * Math.pow(2, lf * 8) * SR;
    let g = Math.pow(2, Math.max(-120 * P / rt60, -127) / 12);
    if (dm >= 0.95) g += 20 * (dm - 0.95) * (1 - g);
    this._ksGain = Math.min(1, g);

    // BRIGHT lowpass y = b·x + (1−b)·y[n−1]  →  phase delay = atan2((1−b)·sin w, 1 − (1−b)·cos w) / w
    const a1 = 1 - b;
    const lpDelay = Math.atan2(a1 * sw, 1 - a1 * cw) / w;

    // STRETCH, Rings string.cc: stretch_point = d(2−d)·0.475 of the period becomes an allpass
    // (−c + z^−D)/(1 − c·z^−D) with c = −0.618·d/(0.15+d). Its phase delay at w is
    // D − 2·atan2(−c·sin wD, 1 − c·cos wD)/w. Used only when both delays are ≥ 4 samples (as Rings).
    let apD = 0, apG = 0, apDelay = 0;
    if (d > 0) {
      apD = P * d * (2 - d) * 0.475;
      apG = -0.618 * d / (0.15 + d);
      const th = w * apD;
      apDelay = apD - 2 * Math.atan2(-apG * Math.sin(th), 1 - apG * Math.cos(th)) / w;
    }
    // In-loop DC blocker (1 − z⁻¹)/(1 − R·z⁻¹): a small phase LEAD at the fundamental
    const R = this._ksDcR;
    const dcDelay = -(Math.atan2(sw, 1 - cw) - Math.atan2(R * sw, 1 - R * cw)) / w;
    let L = P - lpDelay - apDelay - dcDelay;
    if (apD < 4 || L < 4) { apD = 0; apG = 0; L = P - lpDelay - dcDelay; }
    this._ksApD = Math.min(apD, this._ksAp.length - 3);
    this._ksApG = apG;
    this._ksN    = Math.max(2, Math.min(Math.floor(L), this._ksBufLen - 2));
    this._ksFrac = Math.max(0, Math.min(1, L - this._ksN));

    // Exciter lowpass, Plaits/DaisySP StringVoice: cutoff = 4·f · 2^(6·(c − 0.5)), c = b(2−b);
    // stmlib SVF coefficients (g = tan(π fc), r = 1/Q), Q = 1 for DUST.
    const cb = b * (2 - b);
    const fc = Math.min(4 * f * Math.pow(2, (cb - 0.5) * 6), SR * 0.49);
    const ex = this._ksExF;
    ex.g = Math.tan(Math.PI * fc / SR); ex.r = 1.0; ex.h = 1 / (1 + ex.r * ex.g + ex.g * ex.g);
    this._ksExFc = fc;
  }

  // stmlib Svf lowpass tick (TPT state-variable filter)
  ksSvf(st, x) {
    const hp = (x - st.r * st.bp - st.g * st.bp - st.lp) * st.h;
    const bp = st.g * hp + st.bp; st.bp = st.g * hp + bp;
    const lp = st.g * bp + st.lp; st.lp = st.g * bp + lp;
    return lp;
  }

  triggerKS(freq, bright, excite, stretch, pos) {
    const SR  = sampleRate;
    this._ksBright  = Math.max(0.05, Math.min(0.999, bright));
    if (stretch !== undefined) this._b.ksStretch = this._ksStretch = Math.max(0, Math.min(1, stretch));
    if (pos     !== undefined) this._b.ksPos = pos;
    // pluck position = knob + current LFO offset (old LFO clamp: 0…0.5)
    this._ksPos = this._ksPosLfo ? Math.max(0, Math.min(0.5, this._b.ksPos + this._ksPosLfo)) : this._b.ksPos;
    this._ksTF = -1;            // force a retune for this note
    this.ksRetune(freq);
    this._ksAp.fill(0); this._ksApW = 0;
    this._ksExcite  = Math.max(0, Math.min(1, excite));
    this._ksLoopSt  = 0;
    this._ksDcX = 0; this._ksDcY = 0;
    // Burst is written to buf[0..N+1]; the read head sits N samples behind the
    // write head, so start writing just after the burst or the first read is silence.
    this._ksWrPtr   = this._ksN + 1;
    this._ksQuiet   = 0;

    // Excitation: one period of signal, run through the exciter lowpass (BRIGHT-tracking,
    // Plaits/DaisySP StringVoice, Q 0.5 for a pluck) and folded around the loop so the filter's
    // tail is kept. SINE is left unfiltered.
    const excLen = this._ksN + 2;
    this._ksBuf.fill(0);
    const raw = new Float32Array(excLen);
    if (this._ksExcite < 0.25) {
      // Sine burst — tonal, bell-like
      for (let i = 0; i < excLen; i++) raw[i] = 0.9 * Math.sin(2 * Math.PI * i / excLen);
    } else if (this._ksExcite < 0.5) {
      // Soft noise (one-pole filtered) — warm, guitar/harp character
      let s2 = 0;
      for (let i = 0; i < excLen; i++) { s2 = 0.5 * (Math.random() * 2 - 1) + 0.5 * s2; raw[i] = s2; }
    } else if (this._ksExcite < 0.75) {
      // White noise burst — bright, metallic, banjo/sitar character
      for (let i = 0; i < excLen; i++) raw[i] = Math.random() * 2 - 1;
    } else {
      // DUST mode — quiet soft-noise starter; the continuous DUST excitation does the rest
      let s3 = 0;
      for (let i = 0; i < excLen; i++) { s3 = 0.5 * (Math.random() * 2 - 1) + 0.5 * s3; raw[i] = s3 * 0.1; }
    }
    if (this._ksExcite < 0.25) {
      for (let i = 0; i < excLen; i++) this._ksBuf[i] = raw[i];
    } else {
      const st = { lp: 0, bp: 0, g: this._ksExF.g, r: 2.0, h: 0 };          // Q 0.5 → r = 2
      st.h = 1 / (1 + st.r * st.g + st.g * st.g);
      // ×1.6 make-up so the default PLUCK keeps its level (darker BRIGHT still plucks softer, as in Plaits)
      for (let i = 0; i < excLen * 3; i++)
        this._ksBuf[i % excLen] += 1.6 * this.ksSvf(st, i < excLen ? raw[i] : 0);
    }

    // ── Pick position (Jaffe & Smith 1983): comb x[n] − x[n − pos·period] ───────
    // The string is periodic, so the comb wraps around the period. pos 0.5 → even harmonics
    // removed (hollow); pos 0.25 → harmonics 4, 8, 12… removed; 0 → no comb.
    const posDelay = Math.round(this._ksPos * SR / Math.max(20, freq));
    if (posDelay > 1 && posDelay < excLen) {
      const tmp = this._ksBuf.slice(0, excLen);
      for (let i = 0; i < excLen; i++)
        this._ksBuf[i] = tmp[i] - tmp[(i - posDelay + excLen) % excLen];
    }

    this._ksActive = true;
  }

  // ── Plucked string: one sample tick ──────────────────────────────────────
  ksTick(freq) {
    if (!this._ksActive) return 0;
    if (freq !== undefined) this.ksRetune(freq);   // follow glide / pitch env / LFO / FM

    const len = this._ksBufLen;
    const wptr = this._ksWrPtr;
    const N    = this._ksN;

    // Main delay: N + frac samples, linear interpolation
    const rp0 = (wptr - N + len)     % len;
    const rp1 = (wptr - N - 1 + len) % len;
    let s = (1 - this._ksFrac) * this._ksBuf[rp0] + this._ksFrac * this._ksBuf[rp1];

    // ── STRETCH: long allpass (Rings 'stretch_', stmlib DelayLine::Allpass form) ──
    //   read = ap[n − D];  v = s + c·read;  ap[n] = v;  out = −c·v + read
    // Frequency-dependent delay → partials pulled off the harmonic series (piano → bell).
    if (this._ksApD > 0) {
      const ap = this._ksAp, al = ap.length, D = this._ksApD;
      const Di = Math.floor(D), Df = D - Di;
      const r0 = ap[(this._ksApW - Di + al) % al], r1 = ap[(this._ksApW - Di - 1 + al) % al];
      const read = r0 + Df * (r1 - r0);
      const v = s + this._ksApG * read;
      ap[this._ksApW] = v;
      this._ksApW = (this._ksApW + 1) % al;
      s = -this._ksApG * v + read;
    }

    // One-pole loop lowpass (BRIGHT): high partials die faster than low ones
    const loopOut = this._ksBright * s + (1 - this._ksBright) * this._ksLoopSt;
    this._ksLoopSt = loopOut;

    // Loop gain (DECAY → RT60)
    let out = this._ksGain * loopOut;

    // ── DUST — continuous excitation (Plaits / DaisySP StringVoice sustain mode) ──
    //   density = DUST²; Dust(): with probability density, a POSITIVE impulse u/density ∈ [0,1);
    //   scaled by (8 − 6·density)·accent, then lowpassed by the exciter filter (Q 1).
    if (this._ksDust > 0) {
      const df = 0.00005 + 0.99995 * this._ksDust * this._ksDust;
      const u = Math.random();
      // accent 0.08: level-matched so a mid-DUST drone sits near a noise pluck's loudness
      const imp = u < df ? (u / df) * (8 - 6 * df) * 0.08 : 0;
      out += this.ksSvf(this._ksExF, imp);
      this._ksActive = true;
    }

    // In-loop DC blocker (pole 1 − 3/SR) and a safety limit, as in the Plaits string (which
    // limits at ±20; here ±4, the headroom of the stages that follow):
    // DUST's impulses are all positive and the loop is (nearly) lossless at DC, so without
    // this their mean would pile up. Its small phase lead is included in ksRetune's tuning.
    if (out > 4) out = 4; else if (out < -4) out = -4;
    const dcY = out - this._ksDcX + this._ksDcR * this._ksDcY;
    this._ksDcX = out; this._ksDcY = dcY; out = dcY;

    // Write back to delay line
    this._ksBuf[wptr] = out;
    this._ksWrPtr = (wptr + 1) % len;

    // Detect silence — only deactivate if dust is off
    // Only stop after ~0.1 s of continuous silence (a single zero-crossing must not kill the string)
    this._ksQuiet = Math.abs(out) < 1e-6 ? (this._ksQuiet || 0) + 1 : 0;
    if (this._ksDust <= 0 && this._ksQuiet > 4096) this._ksActive = false;

    return out;
  }

  // All waveforms come from one phase accumulator (like a CEM3340-style saw core,
  // which itself offers ramp, triangle and pulse — it has no sine output).
  //   Square:   comparator at 50 % + polyBLEP on both edges (Välimäki 2-point form)
  //   Triangle: folded ramp + polyBLAMP on both corners (slope change ±8 per cycle)
  //   Sine:     exact sine, phase-aligned with the triangle so MORPH blends cleanly

  squareSample(phase, dt) {
    let s = phase < 0.5 ? 1.0 : -1.0;
    s += this.polyBlep(phase,           Math.abs(dt));
    s -= this.polyBlep((phase+0.5)%1.0, Math.abs(dt));
    return s;
  }

  // 2-point polyBLAMP residual (integrated polyBLEP; Välimäki / Esqueda et al.)
  polyBlamp(p, dt) {
    if (p < dt)       { const t = p / dt - 1;       return -t * t * t / 3; }
    if (p > 1.0 - dt) { const t = (p - 1) / dt + 1; return  t * t * t / 3; }
    return 0.0;
  }

  triangleSample(phase, dt) {
    // Folded ramp: rises +4/cycle, falls −4/cycle → slope jumps by +8 at phase 0 and −8 at 0.5.
    // Each corner gets a polyBLAMP scaled by the slope change × dt (measured: ~3 dB less
    // aliasing than no correction; the old step-kernel version added ~9 dB).
    const adt = Math.abs(dt);
    let t = phase < 0.5 ? 4.0*phase - 1.0 : 3.0 - 4.0*phase;
    if (adt > 0) {
      t += 8.0 * adt * this.polyBlamp(phase, adt);
      t -= 8.0 * adt * this.polyBlamp((phase + 0.5) % 1.0, adt);
    }
    return t;
  }

  sineSample(phase, dt) {
    // Exact sine, phase-aligned with the triangle (both −1 at phase 0), so MORPH SIN↔TRI
    // crossfades without a phase jump. A sine has no harmonics, so it needs no BLEP.
    // (Previously a Taylor polynomial labelled "Chebyshev / CEM3340 shaper", peaking at 1.0047.)
    return Math.sin(Math.PI * 0.5 * (phase < 0.5 ? 4.0*phase - 1.0 : 3.0 - 4.0*phase));
  }

  // TIMBRE: triangle-reflection wavefolder (same algorithm as DaisySP Wavefolder — a clean
  // triangle folder, not the Buchla 259's five parallel folding cells).
  // Followed by a classic rational soft clipper, thresh + (x−thresh)/(1+((x−thresh)/(1−thresh))²),
  // applied after the fold; it only acts above 96 % to round the peaks.
  dspSoftClip(x, thresh) {
    const val = Math.abs(x);
    const flip = x < 0;
    let out;
    if (val <= thresh) {
      out = x;
    } else if (val >= 1.0) {
      out = (thresh + 1.0) * 0.5;
      if (flip) out = -out;
    } else {
      const temp = (val - thresh) / (1.0 - thresh);
      out = thresh + (val - thresh) / (1.0 + temp * temp);
      if (flip) out = -out;
    }
    return out;
  }

  foldSample(x) {
    // Triangle reflection fold, then a mild post-fold soft clip
    let v = x;
    for (let i=0;i<16;i++) {
      if (v>=-1 && v<=1) break;
      if (v>1)       v = 2 - v;
      else if (v<-1) v = -2 - v;
    }
    return this.dspSoftClip(v, 0.96);
  }

  applyTimbre(x, amount) {
    if (amount < 0.01) return x;
    return this.foldSample(x * (1.0 + amount * 1.5));
  }

  // carrierSample: all shapes from single phase accumulator (CEM3340 topology)
  carrierSample(phase, instFreq, invSR) {
    const wave = this._waveform;
    const dt   = instFreq * invSR;

    // ── Morph: SIN→TRI→SAW→SQR continuous interpolation ─────────────────────
    // All four share the same phase accumulator — linear crossfade is safe,
    // no phase discontinuity. polyBLEP corrections blend proportionally.
    // Only active for the four base waveforms (not SSAW or PLUCK).
    if (wave === 'sine' || wave === 'triangle' || wave === 'sawtooth' || wave === 'square') {
      const m = Math.max(0, Math.min(3, this._morph));
      const idx  = Math.min(2, Math.floor(m));   // 0,1,2
      const frac = m - idx;
      if (frac < 0.0001) {
        // At integer position — no blend needed, pure waveform
        if (idx === 0) return this.sineSample(phase, dt);
        if (idx === 1) return this.triangleSample(phase, dt);
        if (idx === 2) return this.sawSample(phase, dt);
        return this.squareSample(phase, dt);
      }
      // Fractional — compute both neighbours and interpolate
      let a, b;
      if (idx === 0) { a = this.sineSample(phase, dt);     b = this.triangleSample(phase, dt); }
      else if (idx === 1) { a = this.triangleSample(phase, dt); b = this.sawSample(phase, dt);      }
      else                { a = this.sawSample(phase, dt);      b = this.squareSample(phase, dt);   }
      return a + frac * (b - a);
    }

    if (wave === 'sine')     return this.sineSample(phase, dt);
    if (wave === 'triangle') return this.triangleSample(phase, dt);
    if (wave === 'sawtooth') return this.sawSample(phase, dt);
    if (wave === 'square')   return this.squareSample(phase, dt);

    if (wave === 'supersaw') {
      // Roland JP-8000 Super Saw as measured by Adam Szabo, "How to Emulate the Super Saw" (2010):
      //  · 7 free-running saws; saw j runs at f·(1 + offset_j·detuneCurve(DETUNE))
      //  · detuneCurve: his 11th-order fit (flat "sweet spot" through the middle of the knob)
      //  · MIX: centre = −0.55366x + 0.99785, each of the 6 sides = −0.73764x² + 1.2841x + 0.044372
      //    (no normalisation — the JP gets louder as MIX rises)
      //  · 2-pole high-pass at the fundamental removes the aliasing that lands below the note
      const x  = Math.max(0, Math.min(1, this._detune));
      const dc = ((((((((((10028.7312891634*x - 50818.8652045924)*x + 111363.4808729368)*x
                - 138150.6761080548)*x + 106649.6679158292)*x - 53046.9642751875)*x
                + 17019.9518580080)*x - 3425.0836591318)*x + 404.2703938388)*x
                - 24.1878824391)*x + 0.6717417634)*x + 0.0030115596;
      const m  = Math.max(0, Math.min(1, this._sawMixAmt));
      const cA = -0.55366 * m + 0.99785;
      const sA = -0.73764 * m * m + 1.2841 * m + 0.044372;
      let sum = 0;
      for (let j = 0; j < 7; j++) {
        const df = instFreq * (1 + this._detuneBase[j] * dc) * invSR;
        this._sawPhases[j] += df;
        if (this._sawPhases[j] >= 1.0 || this._sawPhases[j] < 0.0)
          this._sawPhases[j] = ((this._sawPhases[j] % 1.0) + 1.0) % 1.0;
        sum += this.sawSample(this._sawPhases[j], Math.abs(df)) * (j === 3 ? cA : sA);
      }
      // High-pass (RBJ biquad, Q 0.707) tracking the fundamental
      const h = this._ssHp, fc = Math.max(20, Math.min(Math.abs(instFreq), sampleRate * 0.45));
      if (Math.abs(fc - h.f) > h.f * 0.01) {
        h.f = fc;
        const w = 2 * Math.PI * fc / sampleRate, cs = Math.cos(w), al = Math.sin(w) / (2 * 0.7071), a0 = 1 + al;
        h.b0 = (1 + cs) / 2 / a0; h.b1 = -(1 + cs) / a0; h.b2 = h.b0; h.a1 = -2 * cs / a0; h.a2 = (1 - al) / a0;
      }
      const y = h.b0 * sum + h.b1 * h.x1 + h.b2 * h.x2 - h.a1 * h.y1 - h.a2 * h.y2;
      h.x2 = h.x1; h.x1 = sum; h.y2 = h.y1; h.y1 = y;
      return y * 0.27;   // fixed trim: SSAW voice and default settings within ~2 dB of the old level
    }
    return 0;
  }

  // LFO waveform for LFO i at phase 0…1 (identical shapes to the old screen-rate LFO)
  lfoValue(i, phase, shape) {
    const r = this._lfoRand[i];
    switch (shape) {
      case 'sine':      return Math.sin(2 * Math.PI * phase);
      case 'triangle':  return 1 - 4 * Math.abs(phase - 0.5);
      case 'square':    return phase < 0.5 ? 1 : -1;
      case 'sawup':     return 2 * phase - 1;
      case 'sawdown':   return 1 - 2 * phase;
      case 'pink': {
        // Voss–McCartney 1/f: 8 random registers; on each LFO cycle only register ctz(counter)
        // is redrawn (register k every 2^(k+1) cycles), plus one fresh white value per cycle.
        if (!r.pinkRegs) { r.pinkRegs = Array.from({ length: 8 }, () => Math.random() * 2 - 1); r.pinkCtr = 0; r.pinkPrev = 0; r.pinkTarget = 0; }
        if (phase < r.prevPhase) {
          r.pinkCtr = (r.pinkCtr + 1) & 0xff;
          if (r.pinkCtr !== 0) {
            let k = 0; while (!((r.pinkCtr >> k) & 1)) k++;   // count trailing zeros
            r.pinkRegs[k] = Math.random() * 2 - 1;
          }
          r.pinkPrev = r.pinkTarget;
          let sum = Math.random() * 2 - 1; for (let bit = 0; bit < 8; bit++) sum += r.pinkRegs[bit];
          r.pinkTarget = Math.max(-1, Math.min(1, sum / 9 * 2.33));
        }
        r.prevPhase = phase;
        return r.pinkPrev + (r.pinkTarget - r.pinkPrev) * phase;
      }
      case 'randstep':
        if (phase < r.prevPhase) { r.val = r.target; r.target = Math.random() * 2 - 1; }
        r.prevPhase = phase;
        return r.val;
      case 'woggle': {
        // Wogglebug-style: a new random voltage each cycle (stepped), smoothed by an
        // under-damped 2-pole low-pass (Q 1.5, cutoff 1.2 × the LFO rate) — it glides to each
        // new value, overshoots a little and wobbles back, the Wogglebug's 'woggle'.
        let d = phase - r.prevPhase; if (d < 0) d += 1;
        if (phase < r.prevPhase) { r.val = r.target; r.target = (Math.random() * 2 - 1) * 0.75; }
        r.prevPhase = phase;
        if (r.wLp === undefined) { r.wLp = r.val; r.wBp = 0; }
        const fc = Math.min(Math.max(d * sampleRate * 1.2, 0.005), sampleRate / 8);
        const gw = Math.tan(Math.PI * fc / sampleRate), rw = 1 / 1.5, hw = 1 / (1 + rw * gw + gw * gw);
        const hp = (r.val - rw * r.wBp - gw * r.wBp - r.wLp) * hw;
        const bp = gw * hp + r.wBp; r.wBp = gw * hp + bp;
        const lp = gw * bp + r.wLp; r.wLp = gw * bp + lp;
        return lp > 1 ? 1 : lp < -1 ? -1 : lp;
      }
    }
    return 0;
  }

  process(inputs, outputs) {
    const outCar = outputs[0] && outputs[0][0];
    const outMod = outputs[0] && outputs[0][1];
    if (!outCar) return true;
    // Control outputs for nodes outside this worklet: cutoff ×, fold drive +, fold feedback +, delay time +
    const ctl  = outputs[1];
    const cCut = ctl && ctl[0], cFold = ctl && ctl[1], cFb = ctl && ctl[2], cDel = ctl && ctl[3];
    const cl = (x, lo, hi) => x < lo ? lo : x > hi ? hi : x;
    const B  = this._b;

    const invSR   = 1.0 / sampleRate;
    const nyquist = sampleRate * 0.5; // Nyquist — Roland/Buchla VCF downstream limit

    // Cache glide coefficient — only recompute when glideMs changes
    if (this._glideCache !== this._glideMs) {
      this._glideCoeff = this._glideMs > 0
        ? 1.0 - Math.exp(-1.0 / (this._glideMs * 0.001 * sampleRate))
        : 1.0;
      this._glideCache = this._glideMs;
    }
    const glideCoeff = this._glideCoeff;
    const freqCoeff  = this._pitchEnvCoeff < 1.0 ? this._pitchEnvCoeff : glideCoeff;

    // DC blocker coefficient — ~5 Hz one-pole high-pass (standard DC blocker)
    const dcR = 1.0 - (2.0 * Math.PI * 5.0 * invSR);

    for (let i=0; i<outCar.length; i++) {
      // ── Timed messages due on this sample (sequencer hits, pitch, envelopes) ──
      if (this._q.length) {
        const tNow = currentTime + i * invSR;
        while (this._q.length && this._q[0].at <= tNow) this.handle({ data: this._q.shift() });
      }

      // ── Audio-rate LFOs ─────────────────────────────────────────────────────
      // Same depth maths as the old screen-rate LFO, but every sample, and LFO 1 + LFO 2
      // now ADD on the same target (before, the second one overwrote the first).
      let pitchMul = 1, modMul = 1, cutMul = 1, foldAdd = 0, fbAdd = 0, delAdd = 0;
      const cfg = this._lfoCfg;
      if (cfg) {
        const L = cfg.lfos, invS = 1 / sampleRate;
        // cross-rate modulation uses the other LFO's previous sample (unipolar 0…1)
        const r0 = L[0].rate * (1 + ((this._lfoV[1] + 1) / 2) * ((L[1].depthLfoRate || 0) / 100) * 4);
        const r1 = L[1].rate * (1 + ((this._lfoV[0] + 1) / 2) * ((L[0].depthLfoRate || 0) / 100) * 4);
        this._lfoPh[0] += r0 * invS; if (this._lfoPh[0] >= 1) this._lfoPh[0] -= 1;
        this._lfoPh[1] += r1 * invS; if (this._lfoPh[1] >= 1) this._lfoPh[1] -= 1;
        const v0 = this.lfoValue(0, this._lfoPh[0], L[0].shape);
        const v1 = this.lfoValue(1, (this._lfoPh[1] + (cfg.phaseOffset || 0)) % 1, L[1].shape);
        this._lfoV[0] = v0; this._lfoV[1] = v1;
        let sFm = 0, sFold = 0, sMorph = 0, sFb = 0, sCut = 0, sTim = 0, sPitch = 0, sMod = 0, sX = 0, sDel = 0, sStr = 0, sPos = 0;
        for (let j = 0; j < 2; j++) {
          const s = L[j], raw = j ? v1 : v0;
          const v = s.polarity === 'uni' ? (raw + 1) / 2 : raw;   // UNI 0…1, BI −1…+1
          sFm    += v * s.depthFm / 100 * 15;
          sFold  += v * s.depthFold / 100 * 5;
          sMorph += v * s.depthMorph / 100 * 1.5;
          sFb    += v * s.depthFoldFb / 100 * 30;
          sCut   += v * s.depthCutoff / 100 * 48;
          sTim   += v * s.depthTimbre / 100 * 5;
          sX     += v * s.depthXmod / 100;
          sDel   += v * s.depthDelayTime / 100 * B.delay;
          sStr   += v * s.depthKsStretch / 100 * 0.9;
          sPos   += v * s.depthKsPos / 100 * 0.5;
          sPitch += raw * s.depthPitch;                 // CAR PITCH: always bipolar, semitones
          sMod   += raw * (s.depthModPitch / 12 * 2);   // MOD PITCH: always bipolar, octaves on the fader
        }
        this._fmIndex   = sFm    ? cl(B.fmIndex  + sFm,    0, 15)  : B.fmIndex;
        this._xmodAmt   = sX     ? cl(B.xmod     + sX,     0, 1)   : B.xmod;
        this._modShape  = sTim   ? cl(B.modShape + sTim,   0, 5)   : B.modShape;
        this._morph     = sMorph ? cl(B.morph    + sMorph, 0, 3)   : B.morph;
        this._ksStretch = sStr   ? cl(B.ksStretch + sStr,  0, 1)   : B.ksStretch;
        this._ksPosLfo  = sPos;
        if (sPitch) pitchMul = Math.pow(2, sPitch / 12);
        if (sMod && B.faderMode !== 'root') {
          const raw = cl(B.oct + sMod, B.octMin, B.octMax);
          const val = B.faderMode === 'smooth' ? raw : Math.round(raw);
          modMul = Math.pow(2, val - B.oct);
        }
        if (sCut)  cutMul  = Math.pow(2, sCut / 12);
        if (sFold) foldAdd = (cl(B.fold + sFold, 0, 5) - B.fold) / 8;          // fold drive gain = (fold+1)/MAX_FOLD_RANGE(8)
        if (sFb)   fbAdd   = (cl(B.foldFb + sFb, 0, 30) - B.foldFb) / 100;     // feedback gain = % / 100
        if (sDel)  delAdd  = cl(B.delay + sDel, 0.01, 2.0) - B.delay;          // seconds
        // report to the UI ~86×/s (knob modulation markers, status dots, per-strike targets)
      }
      // ~86×/s: LFO values for the UI, and the tick that drives the sequencer clock
      if (++this._lfoUiCtr >= 512) { this._lfoUiCtr = 0; this.port.postMessage({ lfoUi: [this._lfoV[0], this._lfoV[1], this._lfoPh[0], this._lfoPh[1]] }); }
      if (cCut)  cCut[i]  = cutMul;
      if (cFold) cFold[i] = foldAdd;
      if (cFb)   cFb[i]   = fbAdd;
      if (cDel)  cDel[i]  = delAdd;

      // ── Carrier glide ───────────────────────────────────────────────────────
      this._cFreq += (this._cTarget - this._cFreq) * freqCoeff;
      const cF = this._cFreq * pitchMul;   // LFO vibrato after glide (glide must not smear it)

      // ── Karplus-Strong mode — own sample loop, bypasses oscillator entirely ─
      if (this._waveform === 'pluck') {
        this._mFreq += (this._mTarget - this._mFreq) * glideCoeff;
        const mFk = this._mFreq * modMul;
        const pc2 = this._prevCar < -1 ? -1 : this._prevCar > 1 ? 1 : this._prevCar;
        this._mPhase += (mFk + this._xmodAmt * mFk * pc2) * invSR;
        if (this._mPhase >= 1.0 || this._mPhase < 0.0)
          this._mPhase = ((this._mPhase % 1.0) + 1.0) % 1.0;
        const mRawKS    = Math.sin(2.0 * Math.PI * this._mPhase);
        const mSampleKS = this.applyTimbre(mRawKS, this._modShape);
        // The string follows the carrier pitch like Rings' FREQUENCY input: glide, pitch
        // envelope, LFO pitch and FM (MOD→CAR) all bend it. A delay line can't run backwards,
        // so FM on the string stops at 20 Hz instead of going through zero.
        const ksFreq = cF + (this._fmIndex + this._fmBoost) * mFk * mSampleKS;
        const ks = this.ksTick(ksFreq);
        this._prevCar = ks;
        const dcOutKS = ks - this._dcX + dcR * this._dcY;
        this._dcX = ks; this._dcY = dcOutKS;
        outCar[i] = this._ringMod ? dcOutKS * mSampleKS : dcOutKS;   // RING works on the string too
        if (outMod) outMod[i] = mSampleKS;
        continue; // skip normal oscillator path
      }

      // ── Modulator glide ─────────────────────────────────────────────────────
      this._mFreq += (this._mTarget - this._mFreq) * glideCoeff;
      const mF = this._mFreq * modMul;   // LFO MOD PITCH after glide

      // ── X-MOD: previous carrier sample → modulator frequency ───────────────
      // Clamp prevCar to ±1.0 — polyBLEP can produce brief spikes beyond ±1
      // which would cause audible clicks in X-MOD. Analog hardware is
      // naturally band-limited; this clamp is the digital equivalent.
      const prevCarClamped = this._prevCar < -1.0 ? -1.0 : this._prevCar > 1.0 ? 1.0 : this._prevCar;
      const xmodHz    = this._xmodAmt * mF * prevCarClamped;
      const mInstFreq = mF + xmodHz;

      // ── Advance modulator phase — robust modulo wrap (handles TZFM on mod) ──
      this._mPhase += mInstFreq * invSR;
      if (this._mPhase >= 1.0 || this._mPhase < 0.0)
        this._mPhase = ((this._mPhase % 1.0) + 1.0) % 1.0;

      const mRaw    = Math.sin(2.0 * Math.PI * this._mPhase);
      const mSample = this.applyTimbre(mRaw, this._modShape);

      // ── FM: linear through-zero FM, pitch-tracking index (Chowning 1973: index = peak
      //    deviation / modulator frequency). The DX7 uses phase modulation, which matches this
      //    only for a pure sine modulator — with TIMBRE folding the modulator they differ. ───
      const fmHz = (this._fmIndex + this._fmBoost) * mF * mSample;

      // ── Carrier instantaneous frequency — clamped to ±Nyquist ──────────────
      // Keeps the phase increment sane at extreme FM. (It does not stop FM sidebands from
      // aliasing; at very high index it also flattens the deviation peaks.)
      const cInstFreqRaw = cF + fmHz;
      const cInstFreq    = cInstFreqRaw > nyquist ? nyquist : cInstFreqRaw < -nyquist ? -nyquist : cInstFreqRaw;

      // ── Advance carrier phase (TZFM — freely through zero) ─────────────────
      const prevPhase = this._cPhase;
      this._cPhase += cInstFreq * invSR;

      // ── Sync — positive wrap only (Curtis CEM3340 fires on saw reset only) ──
      // Negative phase (TZFM) has no analog equivalent — syncing on negative
      // crossing produces unmusical artifacts. Only positive wrap triggers sync.
      if (this._syncMode !== 'off' && this._cPhase >= 1.0 && prevPhase < 1.0) {
        if (this._syncMode === 'hard') {
          // restart the modulator where it would be after the fraction of this sample since the wrap
          const since = cInstFreq > 0 ? (this._cPhase - 1.0) / (cInstFreq * invSR) : 0;   // 0…1 sample
          this._mPhase = Math.max(0, Math.min(0.999999, since * mInstFreq * invSR));
        } else {
          // SOFT = phase-mirror sync: φ → 1−φ (on a sine this is an instant polarity flip)
          this._mPhase = 1.0 - (((this._mPhase % 1.0) + 1.0) % 1.0);
        }
      }

      // ── Wrap carrier phase — robust modulo ─────────────────────────────────
      if (this._cPhase >= 1.0 || this._cPhase < 0.0)
        this._cPhase = ((this._cPhase % 1.0) + 1.0) % 1.0;

      // ── Generate carrier sample — pass instFreq for correct supersaw FM ─────
      const cSample = this.carrierSample(this._cPhase, Math.abs(cInstFreq), invSR);

      // Store raw carrier for next X-MOD cycle (before DC block)
      this._prevCar = cSample;

      // ── DC blocker — ~5 Hz one-pole high-pass ───────────────────────────────
      const dcOut     = cSample - this._dcX + dcR * this._dcY;
      this._dcX       = cSample;
      this._dcY       = dcOut;

      // Ring mod: carrier × modulator (Cs-L Multiply — four-quadrant VCA)
      // Applied post-DC-blocker so the DC blocker operates on the carrier only
      outCar[i] = this._ringMod ? dcOut * mSample : dcOut;
      if (outMod) outMod[i] = mSample;
    }
    return true;
  }
}
registerProcessor('little-elephant-carrier', LittleElephantOscillator);