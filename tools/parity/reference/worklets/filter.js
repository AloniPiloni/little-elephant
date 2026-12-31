// ── 4-pole ladder filter: Richard van Hoesel's improved Huovilainen model (Teensy Audio
//    Library 2021; DaisySP LadderFilter port by Infrasonic Audio 2022, MIT) ──────────────
// What it keeps from that code:
//   · Huovilainen's one-pole stage with a feed-forward zero (CMJ 2006): y += α·(x/1.3 + 0.3/1.3·x[n−1] − y)
//   · polynomial cutoff→α fit, frequency-dependent resonance correction (Qadjust),
//     passband-gain compensation (pbg 0.5), 2× oversampling with linear interpolation
//   · output taps as DaisySP: LP4 = stage 4, LP2 = stage 2, BP2 = (stage 1 − stage 2)·2
// Saturation: one tanh on the summed input of the first stage, as in that code. (The Ripples
// hardware saturates differently — V2164 VCA poles with an LM13700 OTA in the resonance path —
// but moving the tanh there made 9 of the 12 voices up to 14 dB louder with peaks near 4.7,
// because their sound is built on this input drive. So this stays a van Hoesel ladder.)

class RipplesFilter extends AudioWorkletProcessor {
  constructor() {
    super();
    this._z0 = new Float32Array(4); // TPT stage feedforward state
    this._z1 = new Float32Array(4); // TPT stage feedback state
    this._oldinput  = 0;            // previous input for linear interpolation
    this._cutoff    = 20000;
    this._envMul    = 1;   // filter envelope multiplier (from each strike)
    this._velMul    = 1;   // velocity + key-follow multiplier (from each strike)
    this._envQ      = [];  // scheduled envelope triggers
    this._env       = null;
    this._resonance = 0;
    this._mode      = 'lp4';
    // Cached coefficients — recomputed only when params change
    this._alpha     = 0;
    this._k         = 0;
    this._qadjust   = 1;
    this._pbg       = 0.5;  // passband gain compensation
    this._lastCutoff = -1;
    this._lastRes    = -1;
    this._mq = [];   // timed messages (velocity / key-follow multiplier per hit)
    this.port.onmessage = (e) => {
      const d = e.data;
      if (d && d.at !== undefined && d.at > currentTime) { this._mq.push(d); this._mq.sort((a, b) => a.at - b.at); return; }
      if (e.data.cutoff    !== undefined) this._cutoff    = e.data.cutoff;
      if (e.data.envMul    !== undefined) this._envMul    = e.data.envMul;
      if (e.data.velMul    !== undefined) this._velMul    = e.data.velMul;
      // Filter envelope, run per sample from the strike's audio time (newest strike wins)
      if (e.data.envTrig   !== undefined) { this._envQ.push(e.data.envTrig); this._envQ.sort((a, b) => a.at - b.at); }
      if (e.data.resonance !== undefined) this._resonance = e.data.resonance;
      if (e.data.mode      !== undefined) this._mode      = e.data.mode;
    };
  }

  // Padé tanh (as DaisySP fast_tanh): within ~2.5 % of tanh up to |x| = 3, then hard ±1
  tanh(x) {
    if (x >  3) return  1;
    if (x < -3) return -1;
    const x2 = x * x;
    return x * (27 + x2) / (27 + 9 * x2);
  }

  // Huovilainen one-pole stage (CMJ 2006): input mixed 1/1.3 current + 0.3/1.3 previous sample
  // (a feed-forward zero that improves the match to the analog stage at high cutoff), then a
  // one-pole integrator with coefficient α.
  lpfStage(s, i) {
    const ft = s * 0.76923 + 0.23077 * this._z0[i] - this._z1[i];
    const y  = ft * this._alpha + this._z1[i];
    this._z1[i] = y;
    this._z0[i] = s;
    return y;
  }

  // Coefficients for a cutoff (cheap polynomial — fine to run per sample)
  coeffs(cutoff) {
    const SR = sampleRate;
    if (cutoff !== this._lastCutoff || this._resonance !== this._lastRes) {
      this._lastCutoff = cutoff;
      this._lastRes    = this._resonance;
      // Normalized angular frequency — divided by 2 for 2x oversampling
      const wc  = cutoff * (Math.PI / SR); // π * fc/SR (per OS pass, OS=2x)
      const wc2 = wc * wc;
      // HNM polynomial frequency coefficient (van Hoesel CMJ 2006)
      // More accurate than linear (fc/SR * 1.873) across full audio range
      this._alpha   = 0.9892 * wc - 0.4324 * wc2 + 0.1381 * wc * wc2 - 0.0202 * wc2 * wc2;
      // Resonance Q adjustment — compensates frequency-dependent resonance curve
      this._qadjust = 1.006 + 0.0536 * wc - 0.095 * wc2 - 0.05 * wc2 * wc2;
      // Knob → ladder feedback k, like Ripples: self-oscillation starts at ~75 % of the knob
      // (k = 4), and the last quarter drives it harder (up to k = 5) for a fuller, louder whistle.
      const r = this._resonance;
      this._k = r <= 0.75 ? r / 0.75 * 4.0 : 4.0 + (r - 0.75) / 0.25 * 1.0;
    }
  }

  process(inputs, outputs) {
    const inp = inputs[0]?.[0];
    const lfo = inputs[1]?.[0];          // per-sample cutoff multiplier from the LFOs
    const out = outputs[0]?.[0];
    if (!out) return true;

    const SR  = sampleRate;
    const pbg  = this._pbg;
    const mode = this._mode;

    for (let i = 0; i < out.length; i++) {
      // Filter envelope — exact per sample, from the strike time
      const t = currentTime + i / SR;
      while (this._mq.length && this._mq[0].at <= t) { const m = this._mq.shift(); if (m.velMul !== undefined) this._velMul = m.velMul; }
      while (this._envQ.length && this._envQ[0].at <= t) this._env = this._envQ.shift();
      let envMul = 1;
      const en = this._env;
      if (en) {
        const el = t - en.at;
        if (el >= en.end) this._env = null;
        else envMul = 1 + (en.startMul - 1) * Math.exp(-el / en.tau);
      }
      const cutoff = Math.max(20, Math.min(this._cutoff * envMul * this._velMul * (lfo ? lfo[i] : 1), SR * 0.425));
      this.coeffs(cutoff);
      const alpha = this._alpha, k = this._k, qa = this._qadjust;
      const x = inp ? inp[i] : 0;
      let s1_sum = 0, lp2_sum = 0, lp4_sum = 0;

      // ── 2x internal linear oversampling ────────────────────────────────────
      // Eliminates aliasing from tanh nonlinearity + high-frequency content.
      // Linear interpolation between samples (van Hoesel method).
      for (let os = 0; os < 2; os++) {
        const interp = os * 0.5;
        const ux     = interp * this._oldinput + (1.0 - interp) * x;

        // ── Resonance feedback + input-stage saturation (as van Hoesel / DaisySP) ──
        // pbg (0.5) feeds part of the input into the feedback term, compensating the
        // passband volume loss at high resonance. The tanh then saturates the summed stage
        // input, so loud signals and strong resonance compress together (the drive in every voice).
        const u = this.tanh(ux - (this._z1[3] - pbg * ux) * k * qa);

        // ── 4 cascaded TPT first-order LP stages ────────────────────────────
        const s1 = this.lpfStage(u,  0);
        const s2 = this.lpfStage(s1, 1);
        const s3 = this.lpfStage(s2, 2);
        const s4 = this.lpfStage(s3, 3);

        s1_sum  += s1;
        lp2_sum += s2;
        lp4_sum += s4;
      }
      this._oldinput = x;

      // Average the 2 oversampled passes (boxcar decimation)
      const lp1 = s1_sum  * 0.5;
      const lp2 = lp2_sum * 0.5;
      const lp4 = lp4_sum * 0.5;

      // ── Output modes (Ripples: LP4 / LP2 / BP2) ────────────────────────────
      if      (mode === 'lp4') out[i] = lp4;
      else if (mode === 'lp2') out[i] = lp2;
      // 2-pole band-pass centred on the cutoff: stage 1 − stage 2 (DaisySP BP12 shape). DaisySP
      // scales it ×2 for a 0 dB peak; ×1.3 here (−3.7 dB peak) keeps the BP voices at the
      // loudness they were voiced at (measured within ±1 dB of the old lp2 − lp4 tap).
      else if (mode === 'bp2') out[i] = (lp1 - lp2) * 1.3;
      else                     out[i] = lp4;
    }
    return true;
  }
}
registerProcessor('ripples-filter', RipplesFilter);