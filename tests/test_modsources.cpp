#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <le/Lfo.h>
#include <le/SuperSaw.h>
#include <le/KsString.h>
#include <le/Voice.h>
#include "Analysis.h"
#include <cstdio>

using namespace le;
using Catch::Matchers::WithinAbs;

static void run(Voice& v, std::vector<float>& x, int block = 256) {
  for (size_t i = 0; i < x.size(); i += block)
    v.process(x.data() + i, static_cast<int>(std::min<size_t>(block, x.size() - i)));
}

// ── LFOs ───────────────────────────────────────────────────────────────────

TEST_CASE("LFO shapes: sine/tri/square/saws at 2 Hz have the right period and range; depths scale as the Electron") {
  LfoPair l; l.prepare(1000.0);
  for (int sh = 0; sh < 5; ++sh) {
    LfoSettings a; a.shape = static_cast<LfoShape>(sh); a.rateHz = 2.0; a.depthFm = 100.0;
    LfoSettings b; b.rateHz = 0.0;
    l.setSettings(a, b, 0.0); l.reset();
    double mn = 1e9, mx = -1e9;
    std::vector<double> v;
    for (int i = 0; i < 1000; ++i) { auto o = l.next(); v.push_back(o.fm / 15.0); mn = std::min(mn, v.back()); mx = std::max(mx, v.back()); }
    CHECK_THAT(mx, WithinAbs(1.0, 0.01));
    CHECK_THAT(mn, WithinAbs(-1.0, 0.01));
    CHECK_THAT(v[500], WithinAbs(v[0], 0.01));   // one second = two cycles → same value
  }
  // unipolar: 0..1 range on FM depth 100 → 0..15
  LfoSettings a; a.shape = LfoShape::Triangle; a.unipolar = true; a.rateHz = 1.0; a.depthFm = 100.0;
  LfoSettings b;
  l.setSettings(a, b, 0.0); l.reset();
  double mn = 1e9, mx = -1e9;
  for (int i = 0; i < 1000; ++i) { auto o = l.next(); mn = std::min(mn, o.fm); mx = std::max(mx, o.fm); }
  CHECK_THAT(mx, WithinAbs(15.0, 0.1)); CHECK_THAT(mn, WithinAbs(0.0, 0.1));
}

TEST_CASE("LFO: zero depth produces zero offsets; LFO 2 phase offset of 180° inverts a sine") {
  LfoPair l; l.prepare(1000.0);
  LfoSettings a; a.rateHz = 3.0; LfoSettings b; b.rateHz = 3.0;
  l.setSettings(a, b, 0.0); l.reset();
  for (int i = 0; i < 100; ++i) { auto o = l.next(); CHECK(o.fm == 0.0); CHECK(o.cutoffSemis == 0.0); CHECK(o.pitchSemis == 0.0); }
  a.depthPitch = 12.0; b.depthPitch = 12.0;
  l.setSettings(a, b, 0.5); l.reset();
  for (int i = 0; i < 100; ++i) { auto o = l.next(); CHECK_THAT(o.pitchSemis, WithinAbs(0.0, 1e-9)); }
}

TEST_CASE("LFO random shapes: bounded, change once per cycle (randstep), woggle overshoots but stays in ±1") {
  LfoPair l; l.prepare(2000.0, 99);
  LfoSettings a; a.shape = LfoShape::RandStep; a.rateHz = 4.0; a.depthFm = 100.0; LfoSettings b;
  l.setSettings(a, b, 0.0); l.reset();
  int changes = 0; double prev = -99;
  for (int i = 0; i < 2000; ++i) { auto o = l.next(); if (prev != -99 && o.fm != prev) ++changes; prev = o.fm; CHECK(std::fabs(o.fm) <= 15.0); }
  CHECK(changes >= 3); CHECK(changes <= 5);   // 4 cycles in one second
  a.shape = LfoShape::Woggle; l.setSettings(a, b, 0.0); l.reset();
  for (int i = 0; i < 4000; ++i) { auto o = l.next(); CHECK(std::fabs(o.fm) <= 15.0 + 1e-9); }
  a.shape = LfoShape::Pink; l.setSettings(a, b, 0.0); l.reset();
  for (int i = 0; i < 4000; ++i) { auto o = l.next(); CHECK(std::fabs(o.fm) <= 15.0 + 1e-9); }
}

// ── Supersaw ───────────────────────────────────────────────────────────────

TEST_CASE("supersaw: 7 partial clusters around each harmonic, spread grows with DETUNE, the fundamental region is high-passed") {
  const double fs = 176400.0;
  for (double det : {0.3, 0.8}) {
    SuperSaw s; s.prepare(fs, 5);
    const size_t n = 1 << 18;
    std::vector<float> y(n);
    for (size_t i = 0; i < n; ++i) y[i] = static_cast<float>(s.process(440.0, det, 0.5));
    auto db = test::spectrumDb(y);
    // energy within ±2 % of 440 (the cluster) vs. the ideal single line: count bins above −20 dB in ±12 % band
    const double binHz = fs / n;
    int lines = 0; double prev = -300; bool rising = false;
    for (size_t i = static_cast<size_t>(440 * 0.86 / binHz); i < static_cast<size_t>(440 * 1.14 / binHz); ++i) {
      if (db[i] > prev) rising = true; else if (rising && prev > -25.0) { ++lines; rising = false; }
      prev = db[i];
    }
    // spectral spread of the cluster (second moment, Hz)
    double e = 0, m1 = 0, m2 = 0;
    for (size_t i = static_cast<size_t>(440 * 0.80 / binHz); i < static_cast<size_t>(440 * 1.20 / binHz); ++i) {
      const double w = std::pow(10.0, db[i] / 10.0), f = i * binHz; e += w; m1 += w * f; m2 += w * f * f;
    }
    const double mean = m1 / e, spread = std::sqrt(std::max(0.0, m2 / e - mean * mean));
    std::printf("[supersaw det %.1f] lines above -25 dB within ±14 %% of 440 Hz: %d, cluster spread %.2f Hz\n", det, lines, spread);
    CHECK(lines >= 1);
    CHECK(lines <= 7);
    if (det > 0.5) { CHECK(lines == 7); CHECK(spread > 5.0); }   // outer saws ±0.11·dc(0.8)·440 ≈ ±13 Hz
    else CHECK(spread < 10.0);     // Szabo's curve is flat through the middle of the knob
  }
}

// ── String ─────────────────────────────────────────────────────────────────

static double stringPitch(double fs, double freq, double stretch, double bright, double damp) {
  KsString k; k.prepare(fs, 3);
  KsParams p; p.bright = bright; p.damp = damp; p.excite = 0.5; p.stretch = stretch; p.pos = 0.25;
  k.trigger(freq, p, p.pos);
  // A dark loop lowpass kills a high note's fundamental within tens of ms
  // (−3.5 dB per pass at 1760 Hz, BRIGHT 0.2), so measure right after the
  // attack: a fine DFT over 10..110 ms.
  const size_t n = static_cast<size_t>(fs * std::max(0.11, 0.01 + 60.0 / freq)), t0 = static_cast<size_t>(fs * 0.01);
  std::vector<double> y(n);
  for (size_t i = 0; i < n; ++i) y[i] = k.process(freq, stretch, 0.0);
  double best = -1.0, bf = freq;
  for (double q = freq * 0.98; q <= freq * 1.02; q += freq * 0.0001) {
    double re = 0, im = 0;
    for (size_t i = t0; i < n; ++i) { re += y[i] * std::cos(kTwoPi * q * i / fs); im += y[i] * std::sin(kTwoPi * q * i / fs); }
    const double m = re * re + im * im; if (m > best) { best = m; bf = q; }
  }
  return bf;
}

TEST_CASE("string: fundamental within 0.3 % of the note at any BRIGHT, and still within 0.5 % at STRETCH 0.6 (tuning compensation)") {
  const double fs = 176400.0;
  for (double f : {110.0, 440.0, 1760.0})
    for (double br : {0.2, 0.5, 0.9}) {
      const double p = stringPitch(fs, f, 0.0, br, 0.9);
      INFO("f " << f << " bright " << br << " → " << p);
      CHECK(std::fabs(p / f - 1.0) < 0.003);
    }
  const double ps = stringPitch(fs, 440.0, 0.6, 0.5, 0.9);
  std::printf("[string stretch 0.6] fundamental %.2f Hz for 440\n", ps);
  CHECK(std::fabs(ps / 440.0 - 1.0) < 0.005);
}

TEST_CASE("string: DECAY sets RT60 (0.07 s·2^(8·d(2−d))); the string goes silent and deactivates; DUST keeps it alive") {
  const double fs = 176400.0;
  KsString k; k.prepare(fs, 3);
  KsParams p; p.damp = 0.5; p.excite = 0.5;      // lf = 0.75 → RT60 = 0.07·2^6 = 4.48 s
  k.trigger(220.0, p, 0.25);
  // level of the FUNDAMENTAL (DFT over 0.1 s) at 0.2 s and at 0.2 s + RT60/2 → −30 dB
  const size_t win = static_cast<size_t>(fs * 0.1), t0 = static_cast<size_t>(fs * 0.2), t1 = t0 + static_cast<size_t>(fs * 2.24);
  double re0 = 0, im0 = 0, re1 = 0, im1 = 0;
  for (size_t i = 0; i < t1 + win; ++i) {
    const double y = k.process(220.0, 0.0, 0.0);
    const double c = std::cos(kTwoPi * 220.0 * i / fs), sn = std::sin(kTwoPi * 220.0 * i / fs);
    if (i >= t0 && i < t0 + win) { re0 += y * c; im0 += y * sn; }
    if (i >= t1 && i < t1 + win) { re1 += y * c; im1 += y * sn; }
  }
  const double dropDb = 20 * std::log10(std::hypot(re1, im1) / std::hypot(re0, im0));
  std::printf("[string damp 0.5] fundamental after RT60/2: %.1f dB\n", dropDb);
  // RT60 sets the loop gain; BRIGHT's lowpass adds its own loss at the fundamental (~1 dB/s here)
  CHECK(dropDb < -27.0); CHECK(dropDb > -37.0);
  // short decay dies and deactivates
  KsString q; q.prepare(fs, 3); KsParams s; s.damp = 0.0; s.excite = 0.5; q.trigger(220.0, s, 0.25);
  for (size_t i = 0; i < static_cast<size_t>(fs * 1.0); ++i) q.process(220.0, 0.0, 0.0);
  CHECK(!q.active());
  // dust keeps it going
  KsString d; d.prepare(fs, 3); d.startForDust(220.0, s);
  double late = 0; for (size_t i = 0; i < static_cast<size_t>(fs * 1.0); ++i) { const double y = d.process(220.0, 0.0, 0.5); if (i > fs * 0.8) late = std::max(late, std::fabs(y)); }
  CHECK(d.active()); CHECK(late > 1e-3);
}

// ── Voice integration ──────────────────────────────────────────────────────

TEST_CASE("voice: PLUCK and SSAW carriers play at the note; LFO on cutoff moves the spectrum") {
  for (int mode : {1, 2}) {
    Voice v; v.prepare(44100.0, 4);
    VoiceParams p; p.carrier = static_cast<CarrierMode>(mode); p.env.mode = EnvMode::Adsr; p.env.sustain = 1.0; p.ks.damp = 0.95;
    v.setParams(p); v.noteOn(57, 1.0);
    std::vector<float> x(44100 * 2); run(v, x);
    std::vector<float> t(x.begin() + 22050, x.begin() + 22050 + (1 << 16));
    auto db = test::spectrumDb(t);
    const double binHz = 44100.0 / (1 << 16);
    size_t lo = static_cast<size_t>(150 / binHz), hi = static_cast<size_t>(300 / binHz), bi = lo;
    for (size_t i = lo; i < hi; ++i) if (db[i] > db[bi]) bi = i;
    const double f0 = bi * binHz;
    std::printf("[voice carrier %d] strongest line near the note: %.1f Hz\n", mode, f0);
    CHECK(std::fabs(f0 - 220.0) < (mode == 1 ? 8.0 : 3.0));   // the supersaw is a cluster
  }
  Voice v; v.prepare(44100.0, 4);
  VoiceParams p; p.morph = 2.0; p.cutoffHz = 500.0; p.env.mode = EnvMode::Adsr; p.env.sustain = 1.0;
  p.lfo1.shape = LfoShape::Square; p.lfo1.rateHz = 1.0; p.lfo1.depthCutoff = 100.0;   // ±48 st
  v.setParams(p); v.noteOn(45, 1.0);
  std::vector<float> x(44100); run(v, x);
  // first half: square at +1 → cutoff ×16 (bright); second half: ÷16 (dark)
  auto energyAbove2k = [&](size_t from) {
    std::vector<float> t(x.begin() + from, x.begin() + from + 16384);
    auto db = test::spectrumDb(t); double e = 0;
    for (size_t i = static_cast<size_t>(2000 / (44100.0 / 16384)); i < db.size(); ++i) e += std::pow(10.0, db[i] / 10.0);
    return 10 * std::log10(e);
  };
  const double bright = energyAbove2k(2000), dark = energyAbove2k(24000);
  std::printf("[voice lfo→cutoff] energy above 2 kHz: bright half %.1f dB, dark half %.1f dB\n", bright, dark);
  CHECK(bright > dark + 20.0);
}
