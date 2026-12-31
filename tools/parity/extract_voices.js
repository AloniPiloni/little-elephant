#!/usr/bin/env node
// Pulls DEFAULT_PATCH and VOICE_PATCHES (the twelve SEED voices) out of the
// Electron's index.html into reference/voices.json for the parity harness.
const fs = require('fs'), path = require('path');
const src = fs.readFileSync(process.argv[2], 'utf8');
const grab = (name, endMarker) => {
  const i = src.indexOf(`const ${name} =`); const j = src.indexOf(endMarker, i);
  const code = src.slice(i, j).replace(`const ${name} =`, '').trim().replace(/;$/, '');
  return new Function('return (' + code + ')')();
};
const DEFAULT_PATCH = grab('DEFAULT_PATCH', '\nconst FACTORY_PRESETS');
const VOICE_PATCHES = grab('VOICE_PATCHES', '\nconst VOICE_NAMES');
const out = { default: DEFAULT_PATCH, voices: VOICE_PATCHES };
fs.writeFileSync(path.join(__dirname, 'reference', 'voices.json'), JSON.stringify(out, null, 1));
console.log('voices:', Object.keys(VOICE_PATCHES).join(', '));
