// Envelope drag test for the panel. Needs Playwright (npm i playwright): node drag_test.js /abs/path/to/plugin/ui/index.html
const { chromium } = require('playwright');
(async () => {
  const html = process.argv[2];
  const b = await chromium.launch();
  let fails = 0;
  async function run(name, vals, fx, fy, dx, dy, expectId, check) {
    const p = await b.newPage({ viewport: { width: 1200, height: 760 } });
    const errs = []; p.on('pageerror', e => errs.push(String(e)));
    await p.addInitScript((v) => { window.__log = [];
      window.LE_HOST = { presetLabel: '', voice: '', get: id => v[id], set: (id, x) => { v[id] = x; window.__log.push(['set', id, x]); },
        begin: id => window.__log.push(['begin', id]), end: id => window.__log.push(['end', id]), onChange() {}, applyVoice() {}, applyFactory() {}, loadPresetFile() {}, onScope() {}, onMeter() {}, onLfo() {}, onPreset() {} }; }, vals);
    await p.goto('file://' + html); await p.waitForTimeout(300);
    const r = await p.evaluate(() => { const c = document.querySelector('#envelope-chart').getBoundingClientRect(); return { l: c.left, t: c.top, w: c.width, h: c.height }; });
    const x = r.l + 12 + fx * (r.w - 23), y = r.t + 9 + (1 - fy) * (r.h - 21);
    await p.mouse.move(x, y); await p.mouse.down(); for (let i = 1; i <= 5; i++) await p.mouse.move(x + dx * i / 5, y + dy * i / 5); await p.mouse.up();
    const log = await p.evaluate(() => window.__log);
    const sets = log.filter(e => e[0] === 'set'), ids = [...new Set(sets.map(e => e[1]))];
    const begins = log.filter(e => e[0] === 'begin').length, ends = log.filter(e => e[0] === 'end').length;
    const first = vals[expectId], last = sets.length ? sets[sets.length - 1][2] : NaN;
    const ok = ids.length === 1 && ids[0] === expectId && begins === 1 && ends === 1 && check(first, last) && !errs.length;
    if (!ok) fails++;
    console.log(`${ok ? 'ok  ' : 'FAIL'} ${name}: ${ids.join(',')} ${first} -> ${Number(last).toFixed(1)}  (begin ${begins}, end ${ends})${errs.length ? ' ERR ' + errs[0] : ''}`);
    await p.close();
  }
  const adsr = { env_mode: 2, adsr_attack: 100, env_time: 300, adsr_sustain: 60, adsr_release: 400, env_curve: 0 };
  // span = .1+.3+hold(.12)+.4 = .92 s
  await run('ADSR sustain: drag up 20 px', { ...adsr }, 0.52 / 0.92, 0.6, 0, -20, 'adsr_sustain', (a, z) => z > a + 10);
  await run('ADSR release: drag right 30 px', { ...adsr }, 1.0, 0.0, 30, 0, 'adsr_release', (a, z) => z > a + 80 && z < a + 200);
  await run('ADSR attack: drag right 20 px', { ...adsr }, 0.1 / 0.92, 0.999, 20, 0, 'adsr_attack', (a, z) => z > a + 50 && z < a + 150);
  await run('ADSR decay: drag left 20 px', { ...adsr }, 0.4 / 0.92, 0.6, -20, 0, 'env_time', (a, z) => z < a - 50 && z > a - 150);
  const dec = { env_mode: 0, env_time: 400, env_curve: 0 };
  await run('DECAY time: drag right 40 px', { ...dec }, 0.402 / 1.05, 0.0, 40, 0, 'env_time', (a, z) => z > a + 150 && z < a + 250);
  await run('DECAY curve: drag up 25 px', { ...dec }, 0.122 / 1.05, Math.exp(-7 * 0.3), 0, -25, 'env_curve', (a, z) => z > 30 && z <= 100);
  const bn = { env_mode: 1, bounce_grav: 40, bounce_coeff: 70 };
  const T = 2 * Math.pow(.0075, .4), e = 1 - .09, G = 2 / (T * T); let st = .001 + T, v = e * G * T; const f0 = 2 * v / G;
  for (let n = 0; n < 64; n++) { const fl = 2 * v / G; if (v * v / (2 * G) < .001 || fl < .0005 || st > 12) break; st += fl; v *= e; }
  const span = st * 1.04;
  await run('BOUNCE height: drag down 30 px', { ...bn }, (.001 + T + f0 / 2) / span, e * e, 0, 30, 'bounce_coeff', (a, z) => z < a - 5 && z > 20);
  await run('BOUNCE gravity: drag right 8 px', { ...bn }, (.001 + T) / span, 0.0, 8, 0, 'bounce_grav', (a, z) => z < a - 2 && z > 1);
  console.log(fails ? `${fails} FAILED` : 'ALL ENVELOPE DRAGS OK');
  await b.close();
})();
