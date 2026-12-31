#!/usr/bin/env node
// The Electron Elephant's whole voice, offline: its oscillator and filter
// worklets run as-is under Node; the Web Audio nodes between them (PRE and
// fold WaveShapers, fold feedback through a 128-sample DelayNode, the DC
// IIRFilterNode, master GainNode and the strikeGain envelope automation) are
// re-created here from the same formulas in index.html. Chromium's own 4×
// oversampling inside WaveShaperNode is not reproduced (it is not public),
// so this is the Electron minus that one detail — good to a fraction of a
// dB for level work, which is what it is for.
//
// Same arguments as `le_probe voice`. Prints {"rms_db", "peak_db", "rms_db_1s"}.
// Reference side of the parity harness; the plugin never loads this.

const fs = require('fs');
const path = require('path');
const args = {};
for (let i = 2; i + 1 < process.argv.length; i += 2) args[process.argv[i].replace(/^--/, '')] = process.argv[i + 1];
const num = (k, d) => (args[k] !== undefined ? parseFloat(args[k]) : d);
const str = (k, d) => (args[k] !== undefined ? args[k] : d);
const sr = num('sr', 44100);

global.sampleRate = sr;
global.currentTime = 0;
global.AudioWorkletProcessor = class { constructor() { this.port = { onmessage: null, postMessage: () => {} }; } };
const registry = {};
global.registerProcessor = (name, cls) => { registry[name] = cls; };
for (const f of ['oscillator', 'filter'])
  new Function(fs.readFileSync(path.join(__dirname, 'reference', 'worklets', f + '.js'), 'utf8'))();
const osc = new registry['little-elephant-carrier']();
const flt = new registry['ripples-filter']();
const post = (node, msg) => node.port.onmessage({ data: msg });

// ── settings ────────────────────────────────────────────────────────────────
const note = num('note', 52), vel = num('vel', 100), sec = num('sec', 2), relAt = num('release-at', -1);
const midiToFreq = m => 440 * Math.pow(2, (m - 69) / 12);
const carHz = midiToFreq(note);
const modMode = str('mod-mode', 'sync'), modOct = num('mod-oct', -1);
const modHz = modMode === 'root' ? midiToFreq(num('mod-root', 28)) : carHz * Math.pow(2, modMode === 'sync' ? Math.round(modOct) : modOct);
const carrier = str('carrier', 'morph'), morph = num('morph', 2);
const waveform = carrier === 'ssaw' ? 'supersaw' : carrier === 'pluck' ? 'pluck' : ['sine', 'triangle', 'sawtooth', 'square'][Math.round(morph)];
const fmIndex = num('fm', 0);
const velNorm = vel / 127;
const velFm = num('vel-fm', 0) / 100, velCut = num('vel-cut', 0) / 100, keyCut = num('key-cut', 0) / 100;
const fmBoost = fmIndex * velFm * (velNorm - 1);
const velKeyMul = Math.pow(2, 3 * velCut * velNorm) * Math.pow(2, (note - 60) * keyCut / 12);
post(osc, { cFreq: carHz, mFreq: modHz, waveform, glideMs: num('glide', 0), fmIndex, fmBoost, xmodAmt: num('xmod', 0),
            modShape: num('timbre', 0), syncMode: str('sync', 'off'), morph, ringMod: num('ring', 0) > 0.5,
            detune: num('detune', 0.3), sawMix: num('mix', 0.5), ksDamp: num('ks-decay', 75) / 100, ksDust: num('ks-dust', 0) / 100 });
if (carrier === 'pluck') post(osc, { ksPluck: { freq: carHz, bright: num('ks-bright', 50) / 100, excite: num('ks-excite', 50) / 100,
                                                 stretch: num('ks-stretch', 0) / 100, pos: num('ks-pos', 25) / 100 } });
const cutoffHz = 20 * Math.pow(1000, num('cutoff', 100) / 100);
post(flt, { cutoff: cutoffHz, resonance: num('res', 0) / 100, mode: str('filter', 'lp4'), velMul: velKeyMul });
const fenvAmt = num('fenv', 0), fenvDec = num('fenv-dec', 300);
post(flt, { envTrig: { at: 0, startMul: Math.abs(fenvAmt) < 0.5 ? 1 : Math.pow(2, fenvAmt / 12), tau: fenvDec / 4000, end: fenvDec * 2 / 1000 } });
const penvAmt = num('penv', 0), penvDec = num('penv-dec', 60);
if (Math.abs(penvAmt) > 0.01)
  post(osc, { pitchEnv: { startFreq: carHz * Math.pow(2, penvAmt / 12), targetFreq: carHz,
                          decayCoeff: 1 - Math.exp(-1 / (penvDec * 0.001 * sr / 4)), id: 1 } });

// ── Web Audio nodes re-created ──────────────────────────────────────────────
const N = 8192;
function dspSoftClip(x, thresh) {
  const val = Math.abs(x), flip = x < 0; let out;
  if (val <= thresh) out = x;
  else if (val >= 1) { out = (thresh + 1) * 0.5; if (flip) out = -out; }
  else { const t = (val - thresh) / (1 - thresh); out = thresh + (val - thresh) / (1 + t * t); if (flip) out = -out; }
  return out;
}
function foldSample(x) { let v = x; for (let i = 0; i < 32; i++) { if (v >= -1 && v <= 1) break; if (v > 1) v = 2 - v; else if (v < -1) v = -2 - v; } return dspSoftClip(v, 0.96); }
const symm = num('symm', 0) / 100, pre = num('pre', 0) / 100;
const foldCurve = new Float32Array(N), preCurve = new Float32Array(N);
for (let i = 0; i < N; i++) { const x = (i / (N - 1)) * 2 - 1; foldCurve[i] = foldSample((x + symm / 8) * 8); }
{ const p = Math.max(0, Math.min(1, pre)), k = 1 + 2 * p, b = 0.4 * p;
  const hi = Math.tanh(k * (1 + b)), lo = Math.tanh(k * (b - 1)), mid = (hi + lo) / 2, half = (hi - lo) / 2;
  for (let i = 0; i < N; i++) { const x = ((i / (N - 1)) * 2 - 1) * 4; preCurve[i] = p < 0.001 ? x : (Math.tanh(k * (x + b)) - mid) / half; } }
const shape = (curve, x) => { // WaveShaperNode: input clamped to ±1, linear interpolation between points
  const v = Math.max(-1, Math.min(1, x)), pos = (v + 1) / 2 * (N - 1), i = Math.floor(pos), f = pos - i;
  return i >= N - 1 ? curve[N - 1] : curve[i] + f * (curve[i + 1] - curve[i]);
};
const foldGain = (num('fold', 0) + 1) / 8, foldFb = num('fb', 0) / 100;
const fbDelay = new Float32Array(128); let fbW = 0;   // DelayNode(0) = one render quantum
const dcR = 1 - 2 * Math.PI * 5 / sr; let dcX = 0, dcY = 0;
const master = num('master', 80) / 100 * 0.4;

// ── strikeGain envelope (the automation, evaluated per sample; CURVE 0) ──
const envMode = str('env', 'decay'), T = num('time', 400) / 1000, peak = 0.1 + 0.9 * velNorm;
let env = 0, envT = 0, stage = 'attack', relT = -1;
const coeff = tau => 1 - Math.exp(-1 / (tau * sr));
const atkTau = envMode === 'adsr' ? Math.max(num('attack', 2) / 1000 / 7, 0.0002) : 0.0005;
const atkDur = envMode === 'adsr' ? num('attack', 2) / 1000 : 0.002;
const sus = num('sustain', 60) / 100 * peak, decTau = envMode === 'adsr' ? T / 4 : T / 7, relTau = num('release', 400) / 1000 / 7;
// bounce
const gp = num('grav', 40) / 100, kb = num('coeff', 70) / 100, bT = 2 * Math.pow(0.015 / 2, gp), bG = 2 / (bT * bT), bE = 1 - (1 - kb) * (1 - kb);
function bounce(t) {
  if (t < 0.001) return t / 0.001 * peak;
  let tau = t - 0.001; if (tau < bT) return peak * Math.max(0, 1 - 0.5 * bG * tau * tau);
  let t0 = bT, v = bE * bG * bT;
  for (let n = 0; n < 64; n++) {
    const flight = 2 * v / bG, hMax = v * v / (2 * bG);
    if (hMax < 0.001 || flight < 0.0005 || t0 > 12) return 0;
    if (tau < t0 + flight) { const u = tau - t0; return peak * Math.max(0, v * u - 0.5 * bG * u * u); }
    t0 += flight; v *= bE;
  }
  return 0;
}
function envNext() {
  const dt = 1 / sr; envT += dt;
  if (envMode === 'bounce') return bounce(envT);
  if (relT >= 0) { env += (0.0001 - env) * coeff(relTau); return env; }
  if (stage === 'attack') { env += (peak - env) * coeff(atkTau); if (envT >= atkDur) stage = 'decay'; return env; }
  env += ((envMode === 'adsr' ? Math.max(0.001, sus) : 0.0001) - env) * coeff(decTau);
  return env;
}

// ── run ─────────────────────────────────────────────────────────────────────
const block = 128, total = Math.round(sr * sec);
const oscOut = [new Float32Array(block), new Float32Array(block)];
const ctl = [new Float32Array(block), new Float32Array(block), new Float32Array(block), new Float32Array(block)];
const fIn = [new Float32Array(block)], fLfo = [new Float32Array(block)], fOut = [new Float32Array(block)];
let e = 0, e1 = 0, pk = 0;
const outFile = str('out', '') ? new Float32Array(total) : null;
for (let s = 0; s < total; s += block) {
  global.currentTime = s / sr;
  osc.process([], [oscOut, ctl]);
  for (let i = 0; i < block; i++) {
    const x = oscOut[0][i];
    const preOut = shape(preCurve, x / 4);
    const u = preOut * (foldGain + ctl[1][i]) + (foldFb + ctl[2][i]) * fbDelay[fbW];
    const y = shape(foldCurve, u);
    fbDelay[fbW] = y; fbW = (fbW + 1) % 128;
    const d = y - dcX + dcR * dcY; dcX = y; dcY = d;
    fIn[0][i] = d; fLfo[0][i] = ctl[0][i];
  }
  flt.process([fIn, fLfo], [fOut]);
  for (let i = 0; i < block; i++) {
    const t = s + i; if (t >= total) break;
    if (relAt >= 0 && relT < 0 && t >= relAt * sr && envMode === 'adsr') relT = t;
    const v = fOut[0][i] * master * envNext();
    e += v * v; if (t < sr) e1 += v * v; pk = Math.max(pk, Math.abs(v));
    if (outFile) outFile[t] = v;
  }
}
if (outFile) fs.writeFileSync(str('out', ''), Buffer.from(outFile.buffer));
const n1 = Math.min(total, sr);
console.log(JSON.stringify({ rms_db: 20 * Math.log10(Math.sqrt(e / total) + 1e-12), peak_db: 20 * Math.log10(pk + 1e-12), rms_db_1s: 20 * Math.log10(Math.sqrt(e1 / n1) + 1e-12) }));
