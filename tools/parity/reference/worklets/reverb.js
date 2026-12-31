class BlackholeProcessor extends AudioWorkletProcessor {
  constructor() {
    super();
    this._decay   = 0.85;
    this._shimmer = 0.0;
    this._pitch   = 2.0;

    this.port.onmessage = (e) => {
      if (e.data.gravity !== undefined) {
        // GRAVITY (−0.5…+0.5) → tail length. _decay keeps the old mapping (0.525…0.97); process()
        // converts it to Dattorro's 'decay' so every GRAVITY setting keeps the tail length it had
        // before the tank was corrected (see there).
        const g = e.data.gravity;
        this._decay = g > 0 ? 0.85 + g * 0.24 : 0.85 + g * 0.65;
      }
      if (e.data.shimmer !== undefined) this._shimmer = e.data.shimmer;
      if (e.data.pitch   !== undefined) this._pitch   = e.data.pitch;
    };

    const S = sampleRate / 29761; // scale all lengths from Dattorro paper SR
    const r = n => Math.round(n * S);

    // ── Input section ─────────────────────────────────────────────────────────
    this._bwState = 0; // bandwidth (input lowpass) state

    // Input diffusers — 4 allpass in series (Dattorro Fig.1, nodes 13-22)
    this._id = [
      { buf: new Float32Array(r(142)+1), ptr:0, len:r(142), g:0.75  },
      { buf: new Float32Array(r(107)+1), ptr:0, len:r(107), g:0.75  },
      { buf: new Float32Array(r(379)+1), ptr:0, len:r(379), g:0.625 },
      { buf: new Float32Array(r(277)+1), ptr:0, len:r(277), g:0.625 },
    ];

    // ── Tank — Side A (nodes 23-39) ───────────────────────────────────────────
    const excursion = r(16);
    this._excursion = excursion;
    // Modulated allpass (decay diffusion 1: coefficient −0.70, opposite sign to the input diffusers)
    this._apA1 = { buf: new Float32Array(r(672)+excursion+2), ptr:0, baseLen:r(672) };
    // Long delay
    this._dA1  = { buf: new Float32Array(r(4453)+1), ptr:0, len:r(4453) };
    // Damping filter state
    this._dampA = 0;
    // Allpass with decay diffusion 2 = decay + 0.15, limited to 0.25…0.5 (Dattorro Table 1)
    this._apA2 = { buf: new Float32Array(r(1800)+1), ptr:0, len:r(1800) };
    // Medium delay
    this._dA2  = { buf: new Float32Array(r(3720)+1), ptr:0, len:r(3720) };

    // ── Tank — Side B (nodes 46-63) ───────────────────────────────────────────
    this._apB1 = { buf: new Float32Array(r(908)+excursion+2), ptr:0, baseLen:r(908) };
    this._dB1  = { buf: new Float32Array(r(4217)+1), ptr:0, len:r(4217) };
    this._dampB = 0;
    this._apB2 = { buf: new Float32Array(r(2656)+1), ptr:0, len:r(2656) };
    this._dB2  = { buf: new Float32Array(r(3163)+1), ptr:0, len:r(3163) };

    // ── LFO modulation (two slow sine LFOs, slightly different rates) ─────────
    this._lfoA = 0.0;
    this._lfoB = Math.PI; // half-cycle offset for stereo
    this._lfoRateA = (2 * Math.PI * 0.5)  / sampleRate; // 0.5 Hz
    this._lfoRateB = (2 * Math.PI * 0.31) / sampleRate; // 0.31 Hz prime-ish

    // ── Output taps: Dattorro (1997) Table 2, 7 per channel, scaled to the sample rate ──
    // Node names in the paper → here: 24_30 = dA1, 31_33 = apA2, 33_39 = dA2,
    //                                   48_54 = dB1, 55_59 = apB2, 59_63 = dB2
    this._tL = [r(266), r(2974), r(1913), r(1996), r(1990), r(187), r(1066)];
    this._tR = [r(353), r(3627), r(1228), r(2673), r(2111), r(335), r(121)];
    this._endA = 0;   // delayed outputs of dA2 / dB2 from the previous sample (the tank's cross-feed)
    this._endB = 0;

    // ── Shimmer pitch shifter ─────────────────────────────────────────────────
    const GRAIN      = Math.round(sampleRate * 0.06);
    this._grainSize  = GRAIN;
    this._pitchBufL  = new Float32Array(GRAIN * 8);
    this._pitchBufR  = new Float32Array(GRAIN * 8);
    this._pbufLen    = GRAIN * 8;
    this._pWriteIdx  = 0;
    this._grains     = [{ readPos: 0 }, { readPos: GRAIN * 0.5 }];
    this._prevL      = 0;
    this._prevR      = 0;
  }

  // ── Schroeder allpass — correct implementation ────────────────────────────
  // v[n] = x + g*v[n-N],  y[n] = v[n-N] - g*v[n]
  ap(node, x) {
    const buf = node.buf, len = node.len + 1, ptr = node.ptr, g = node.g;
    const d = buf[ptr];
    const w = x + g * d;
    buf[ptr] = w;
    node.ptr = (ptr + 1) % len;
    return d - g * w;
  }

  // ── Modulated allpass — delay length varies by ±excursion, linear-interpolated read ──
  apMod(node, x, g, modSamples) {
    const buf = node.buf, bufLen = buf.length, ptr = node.ptr;
    const readLen = node.baseLen + modSamples;
    const ri = ptr - readLen;
    const i0 = Math.floor(ri), fr = ri - i0;
    const a0 = buf[((i0 % bufLen) + bufLen) % bufLen], a1 = buf[(((i0 + 1) % bufLen) + bufLen) % bufLen];
    const d = a0 + fr * (a1 - a0);
    const w = x + g * d;
    buf[ptr] = w;
    node.ptr = (ptr + 1) % bufLen;
    return d - g * w;
  }

  // ── Delay line — write and read ───────────────────────────────────────────
  delWR(node, x) {
    const buf = node.buf, len = node.len + 1, ptr = node.ptr;
    const out = buf[ptr];
    buf[ptr] = x;
    node.ptr = (ptr + 1) % len;
    return out;
  }

  // Read at offset samples before current write pointer
  tap(node, offset) {
    const buf = node.buf, len = buf.length, ptr = node.ptr;
    return buf[((ptr - 1 - offset) % len + len * 4) % len];
  }

  // Read from modulated-AP buffer at offset
  tapBuf(node, offset) {
    const buf = node.buf, len = buf.length, ptr = node.ptr;
    return buf[((ptr - 1 - offset) % len + len * 4) % len];
  }

  // ── Shimmer pitch shifter ─────────────────────────────────────────────────
  hann(pos, size) { return 0.5 * (1.0 - Math.cos(2 * Math.PI * pos / size)); }

  shimmerProcess(sL, sR) {
    const len = this._pbufLen, grain = this._grainSize, wi = this._pWriteIdx;
    this._pitchBufL[wi] = sL;
    this._pitchBufR[wi] = sR;
    this._pWriteIdx = (wi + 1) % len;
    let outL = 0, outR = 0;
    for (const g of this._grains) {
      const pos = ((g.readPos % grain) + grain) % grain;
      const win = this.hann(pos, grain);
      const ri  = ((wi - grain + g.readPos) % len + len * 4) % len;
      const i0  = Math.floor(ri), i1 = (i0 + 1) % len;   // whole-number indexes (fractional ones read undefined → NaN)
      const frac = ri - i0;
      outL += win * (this._pitchBufL[i0] + frac * (this._pitchBufL[i1] - this._pitchBufL[i0]));
      outR += win * (this._pitchBufR[i0] + frac * (this._pitchBufR[i1] - this._pitchBufR[i0]));
      // The write head already advances 1 sample per sample, so the read offset moves by
      // (pitch − 1): net read speed = pitch → OCT ×2, 5TH ×1.5, −OCT ×0.5.
      g.readPos += this._pitch - 1;
      if (g.readPos >= grain) g.readPos -= grain;
      if (g.readPos <  0    ) g.readPos += grain;
    }
    return [outL * 0.5, outR * 0.5];
  }

  process(inputs, outputs) {
    const inBuf = inputs[0] && inputs[0][0];
    const inBufR = inputs[0] && inputs[0][1];   // right channel (ping-pong right echoes)
    const outL  = outputs[0] && outputs[0][0];
    const outR  = outputs[0] && outputs[0][1];
    if (!outL) return true;

    // Dattorro's 'decay' multiplies four times per trip around the tank; the old tank applied
    // _decay twice per trip, and its trip was 1.468× shorter (dA2/dB2 were short-circuited:
    // 21589 / 14706 samples). decay⁴ = (_decay²)^1.468 → decay = _decay^(2·1.468/4) keeps each
    // GRAVITY setting's RT60 where it was.
    const decay    = Math.pow(Math.min(Math.max(this._decay, 0.0), 0.999), 2 * 1.468 / 4);
    const decDiff1 = -0.70;
    const decDiff2 = Math.min(Math.max(decay + 0.15, 0.25), 0.5); // Dattorro Table 1: floor=0.25, ceiling=0.5
    const bandwidth = 0.9995;
    const damping   = 0.55;   // tank lowpass, a darker choice than Dattorro's 0.0005 (≈ 4 kHz roll-off)
    const shimmer   = Math.min(Math.max(this._shimmer, 0.0), 1.0);

    for (let i = 0; i < outL.length; i++) {
      const x = inBuf ? (inBufR ? (inBuf[i] + inBufR[i]) * 0.05 : inBuf[i] * 0.1) : 0;

      // Shimmer: pitch-shifted reverb fed back into tank input
      let xIn = x;
      if (shimmer > 0.001) {
        const [shL, shR] = this.shimmerProcess(this._prevL, this._prevR);
        // 0.045: with the corrected (longer, denser) tank, max GRAVITY + max SHIMMER still fades
        // slowly (measured over 60 s of a sustained input); 0.12 made that setting grow without end.
        xIn += (shL + shR) * 0.5 * shimmer * 0.045;
      }

      // ── Input section ──────────────────────────────────────────────────────
      // Bandwidth filter (one-pole lowpass — controls input HF)
      this._bwState += bandwidth * (xIn - this._bwState);
      let sig = this._bwState;

      // 4 series allpass diffusers
      sig = this.ap(this._id[0], sig);
      sig = this.ap(this._id[1], sig);
      sig = this.ap(this._id[2], sig);
      sig = this.ap(this._id[3], sig);

      // ── LFO advance ────────────────────────────────────────────────────────
      this._lfoA += this._lfoRateA;
      this._lfoB += this._lfoRateB;
      const modA = this._excursion * Math.sin(this._lfoA);
      const modB = this._excursion * Math.sin(this._lfoB);

      // ── Tank (Dattorro 1997, Fig. 1) ───────────────────────────────────────
      // Each side: diffused input + the OTHER side's delayed output × decay → modulated allpass
      // → long delay → damping lowpass → × decay → allpass → delay → (× decay into the other side)
      const feedB = this._endB, feedA = this._endA;

      // ── Side A ─────────────────────────────────────────────────────────────
      let a = sig + feedB * decay;
      a = this.apMod(this._apA1, a, decDiff1, modA);
      a = this.delWR(this._dA1, a);
      this._dampA += damping * (a - this._dampA);
      a = this._dampA * decay;
      this._apA2.g = decDiff2;
      a = this.ap(this._apA2, a);
      const endA = this.delWR(this._dA2, a);

      // ── Side B ─────────────────────────────────────────────────────────────
      let b = sig + feedA * decay;
      b = this.apMod(this._apB1, b, decDiff1, modB);
      b = this.delWR(this._dB1, b);
      this._dampB += damping * (b - this._dampB);
      b = this._dampB * decay;
      this._apB2.g = decDiff2;
      b = this.ap(this._apB2, b);
      const endB = this.delWR(this._dB2, b);
      this._endA = endA; this._endB = endB;

      // ── Output taps (Dattorro Table 2) ─────────────────────────────────────
      const tL = this._tL, tR = this._tR;
      const L =
        + this.tap(this._dB1, tL[0])
        + this.tap(this._dB1, tL[1])
        - this.tapBuf(this._apB2, tL[2])
        + this.tap(this._dB2, tL[3])
        - this.tap(this._dA1, tL[4])
        - this.tapBuf(this._apA2, tL[5])
        - this.tap(this._dA2, tL[6]);
      const R =
        + this.tap(this._dA1, tR[0])
        + this.tap(this._dA1, tR[1])
        - this.tapBuf(this._apA2, tR[2])
        + this.tap(this._dA2, tR[3])
        - this.tap(this._dB1, tR[4])
        - this.tapBuf(this._apB2, tR[5])
        - this.tap(this._dB2, tR[6]);

      this._prevL = L;
      this._prevR = R;

      // Dattorro scales the tap sums by 0.6; 0.8 here keeps the wet level where it was voiced
      // (the old 8-tap mix was 2.5 dB hotter). tanh is only a safety limiter at these levels.
      outL[i] = Math.tanh(L * 0.8);
      if (outR) outR[i] = Math.tanh(R * 0.8);
    }
    return true;
  }
}
registerProcessor('blackhole-processor', BlackholeProcessor);