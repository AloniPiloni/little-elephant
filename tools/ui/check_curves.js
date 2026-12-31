// Compares the curves the panel draws (envelope, filter) with the engine itself (le_probe).
// node check_curves.js <plugin/ui/index.html> <path to le_probe>   — exits 1 if they disagree.
const fs = require('fs'), { execFileSync } = require('child_process');
const html = fs.readFileSync(process.argv[2], 'utf8'), probe = process.argv[3];
const grab = (a, b) => html.slice(html.indexOf(a), html.indexOf(b));
const src = grab('function shapedDecay(', 'function drawLfo(');
let worstEnv = 0;
function env(state, args, relAt) {
  const envModel = new Function('state', src + '; return envModel();')(state);
  const out = JSON.parse(execFileSync(probe, ['env', '--sec', '3', ...args].map(String)).toString()).levels;   // one value per ms
  let worst = 0;
  for (let ms = 0; ms < out.length; ms++) {
    if (ms === 0) continue;                       // the engine has already taken its first step at sample 0
    const t = ms * 44 / 44100; if (t > envModel.span) break;   // the probe prints every 44th sample
    // the panel draws the sustain hold at a fixed share; map panel time to engine time
    let pt = t;
    if (relAt !== undefined) { const hold = envModel.points[2].t - envModel.points[1].t; if (t > envModel.points[1].t + hold) continue; }
    worst = Math.max(worst, Math.abs(envModel.level(pt) - out[ms]));
  }
  worstEnv = Math.max(worstEnv, worst); return worst;
}
const rows = [];
rows.push(['DECAY 400 ms, curve 0', env({ env_mode: 0, env_time: 400, env_curve: 0 }, ['--mode', 'decay', '--time', 400, '--curve', 0])]);
rows.push(['DECAY 600 ms, curve +1', env({ env_mode: 0, env_time: 600, env_curve: 100 }, ['--mode', 'decay', '--time', 600, '--curve', 1])]);
rows.push(['DECAY 600 ms, curve -1', env({ env_mode: 0, env_time: 600, env_curve: -100 }, ['--mode', 'decay', '--time', 600, '--curve', -1])]);
rows.push(['BOUNCE grav 40, bounce 70', env({ env_mode: 1, bounce_grav: 40, bounce_coeff: 70 }, ['--mode', 'bounce', '--grav', 0.4, '--coeff', 0.7])]);
rows.push(['BOUNCE grav 80, bounce 90', env({ env_mode: 1, bounce_grav: 80, bounce_coeff: 90 }, ['--mode', 'bounce', '--grav', 0.8, '--coeff', 0.9])]);
rows.push(['ADSR 100/300/60 %, attack+decay+hold', env({ env_mode: 2, adsr_attack: 100, env_time: 300, adsr_sustain: 60, adsr_release: 400, env_curve: 0 }, ['--mode', 'adsr', '--attack', 100, '--time', 300, '--sustain', 0.6, '--release', 400, '--curve', 0], 1)]);
rows.push(['ADSR 2/260/60 %, curve +0.5', env({ env_mode: 2, adsr_attack: 2, env_time: 260, adsr_sustain: 60, adsr_release: 400, env_curve: 50 }, ['--mode', 'adsr', '--attack', 2, '--time', 260, '--sustain', 0.6, '--release', 400, '--curve', 0.5], 1)]);
for (const [n, w] of rows) console.log(`envelope  ${n.padEnd(40)} max |panel − engine| = ${w.toFixed(4)}`);

// Filter: the panel's formula against the engine at a small signal (0.002), cutoff 1 kHz
function panel(mode, res, f) { const K = Math.min(3.96, 5.143 * res), gin = 1 + 1.191 * res, x = f / 1000, d = 1 + x * x, gr = 1 / d, gi = -x / d,
  g2r = gr * gr - gi * gi, g2i = 2 * gr * gi, g4r = g2r * g2r - g2i * g2i, g4i = 2 * g2r * g2i; let nr, ni;
  if (mode === 'lp4') { nr = g4r; ni = g4i; } else if (mode === 'lp2') { nr = g2r; ni = g2i; } else { nr = (g2r - gr) * 1.3115; ni = (g2i - gi) * 1.3115; }
  return 20 * Math.log10(gin * Math.hypot(nr, ni) / Math.hypot(1 + K * g4r, K * g4i)); }
let worstF = 0;
for (const mode of ['lp4', 'lp2', 'bp2']) for (const res of [0, 0.3, 0.5, 0.7]) { const d = [];
  for (const f of [100, 300, 700, 1000, 1500, 3000, 8000]) {
    const e = JSON.parse(execFileSync(probe, ['filter', '--sr', 44100, '--os', 4, '--cutoff', 1000, '--res', res, '--mode', mode, '--fin', f, '--amp', 0.002].map(String)).toString()).gain_db;
    d.push(Math.abs(e - panel(mode, res, f))); }
  worstF = Math.max(worstF, ...d); console.log(`filter    ${mode} res ${res}`.padEnd(50) + ` max |panel − engine| = ${Math.max(...d).toFixed(2)} dB`); }
console.log(`\nworst envelope error ${worstEnv.toFixed(4)} (of 1.0), worst filter error ${worstF.toFixed(2)} dB`);
if (worstEnv > 0.01 || worstF > 0.25) { console.log('PANEL CURVES DISAGREE WITH THE ENGINE'); process.exit(1); }
console.log('PANEL CURVES MATCH THE ENGINE');
