#!/usr/bin/env node
// Runs the Electron Elephant's oscillator worklet offline (Node shim for
// AudioWorkletProcessor) and writes raw float32 samples to a file, so the
// port can be compared against it numerically.
//
//   node elephant_render.js --out ref.f32 --sr 44100 --sec 4 --car 440 --mod 440
//        --index 6 --xmod 0 --timbre 2.6 --morph 2 --sync off|hard|soft --ring 0|1
//        [--settle 0]  [--glide-step-at <sec> --glide-to <hz> --glide-ms <ms>]
//
// This is the reference side of the parity harness. The plugin never
// loads this code; only tools/parity/compare.py does.

const fs = require('fs');
const path = require('path');

const args = {};
for (let i = 2; i + 1 < process.argv.length; i += 2) args[process.argv[i].replace(/^--/, '')] = process.argv[i + 1];
const num = (k, d) => (args[k] !== undefined ? parseFloat(args[k]) : d);
const sr = num('sr', 44100), sec = num('sec', 4);

// ── Shim for the AudioWorklet environment ─────────────────────────────────
global.sampleRate = sr;
global.currentTime = 0;
global.AudioWorkletProcessor = class {
  constructor() { this.port = { onmessage: null, postMessage: () => {} }; }
};
const registry = {};
global.registerProcessor = (name, cls) => { registry[name] = cls; };
const src = fs.readFileSync(path.join(__dirname, 'reference', 'worklets', 'oscillator.js'), 'utf8');
new Function(src)();
const Osc = registry['little-elephant-carrier'];
const osc = new Osc();
const post = (msg) => osc.port.onmessage({ data: msg });

const morph = num('morph', 2);
const carrier = args.carrier || 'morph';
const waveform = carrier === 'ssaw' ? 'supersaw' : carrier === 'pluck' ? 'pluck' : ['sine', 'triangle', 'sawtooth', 'square'][Math.round(morph)];
post({
  cFreq: num('car', 440), mFreq: num('mod', 440), waveform,
  glideMs: num('glide-ms', 0), fmIndex: num('index', 0), xmodAmt: num('xmod', 0),
  modShape: num('timbre', 0), syncMode: args.sync || 'off', morph, ringMod: num('ring', 0) > 0,
  detune: num('detune', 0.3), sawMix: num('mix', 0.5),
  ksDamp: num('ks-damp', 0.75), ksDust: num('ks-dust', 0),
});
// Supersaw start phases are Math.random() in the Electron; a parity run pins them.
if (args['ss-phases']) args['ss-phases'].split(',').slice(0, 7).forEach((v, i) => { osc._sawPhases[i] = parseFloat(v); });
if (carrier === 'pluck') post({ ksPluck: { freq: num('car', 440), bright: num('ks-bright', 0.5), excite: num('ks-excite', 0.5),
                                            stretch: num('ks-stretch', 0), pos: num('ks-pos', 0.25) } });

const total = Math.round(sr * sec);
const out = new Float32Array(total);
const modOut = new Float32Array(total);
const block = 128;
const buf = [new Float32Array(block), new Float32Array(block)];
const ctl = [new Float32Array(block), new Float32Array(block), new Float32Array(block), new Float32Array(block)];
let stepDone = false;
for (let n = 0; n < total; n += block) {
  global.currentTime = n / sr;
  if (args['glide-step-at'] !== undefined && !stepDone && n / sr >= num('glide-step-at', 0)) {
    post({ cFreq: num('glide-to', 880) }); stepDone = true;
  }
  osc.process([], [buf, ctl]);
  const m = Math.min(block, total - n);
  out.set(buf[0].subarray(0, m), n);
  modOut.set(buf[1].subarray(0, m), n);
}
fs.writeFileSync(args.out || 'ref.f32', Buffer.from(out.buffer));
if (args['mod-out']) fs.writeFileSync(args['mod-out'], Buffer.from(modOut.buffer));
console.log(`elephant worklet: ${total} samples at ${sr} Hz -> ${args.out || 'ref.f32'}`);
