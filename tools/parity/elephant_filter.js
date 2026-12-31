#!/usr/bin/env node
// Runs the Electron Elephant's filter worklet (the van Hoesel ladder it
// called "Ripples") offline on a single sine and prints the gain at that
// frequency, so the port's genuine Ripples can be compared against it.
//
//   node elephant_filter.js --sr 44100 --cutoff 1000 --res 0.5 --mode lp4 --fin 1000 [--amp 0.2]
//
// Reference side of the parity harness; the plugin never loads this.

const fs = require('fs');
const path = require('path');
const args = {};
for (let i = 2; i + 1 < process.argv.length; i += 2) args[process.argv[i].replace(/^--/, '')] = process.argv[i + 1];
const num = (k, d) => (args[k] !== undefined ? parseFloat(args[k]) : d);
const sr = num('sr', 44100), fc = num('cutoff', 1000), res = num('res', 0), fin = num('fin', 1000), amp = num('amp', 0.2);

global.sampleRate = sr;
global.currentTime = 0;
global.AudioWorkletProcessor = class { constructor() { this.port = { onmessage: null, postMessage: () => {} }; } };
const registry = {};
global.registerProcessor = (name, cls) => { registry[name] = cls; };
new Function(fs.readFileSync(path.join(__dirname, 'reference', 'worklets', 'filter.js'), 'utf8'))();
const f = new registry['ripples-filter']();
f.port.onmessage({ data: { cutoff: fc, resonance: res, mode: args.mode || 'lp4' } });

const block = 128, n = Math.round(sr * 0.5);
const inp = [new Float32Array(block)], out = [new Float32Array(block)];
let re = 0, im = 0, cnt = 0;
for (let s = 0; s < n; s += block) {
  for (let i = 0; i < block; i++) inp[0][i] = amp * Math.sin(2 * Math.PI * fin * (s + i) / sr);
  global.currentTime = s / sr;
  f.process([inp, []], [out]);
  for (let i = 0; i < block; i++) {
    const t = s + i; if (t <= n / 2) continue;
    re += out[0][i] * Math.cos(2 * Math.PI * fin * t / sr);
    im += out[0][i] * Math.sin(2 * Math.PI * fin * t / sr);
    cnt++;
  }
}
console.log(JSON.stringify({ gain_db: 20 * Math.log10(2 * Math.sqrt(re * re + im * im) / cnt / amp) }));
