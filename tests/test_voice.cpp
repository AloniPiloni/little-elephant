#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <le/Wavefolder.h>
#include <le/Ripples.h>
#include <le/Envelopes.h>
#include <le/Voice.h>
#include "Analysis.h"
#include <cstdio>

using namespace le;
using Catch::Matchers::WithinAbs;

static void run(Voice& v, std::vector<float>& x, int block = 256) {
  for (size_t i = 0; i < x.size(); i += block)
    v.process(x.data() + i, static_cast<int>(std::min<size_t>(block, x.size() - i)));
}

// ── Wavefolder ─────────────────────────────────────────────────────────────

// The Electron's iterative reflection, verbatim, as the reference.
static double electronFold(double x) {
  double v = x;
  for (int i = 0; i < 32; ++i) {
    if (v >= -1 && v <= 1) break;
    if (v > 1) v = 2 - v; else if (v < -1) v = -2 - v;
  }
  return softClip(v, 0.96);
}

TEST_CASE("fold curve equals the Electron's buildFoldCurve over its whole input range") {
  for (double symm : {-1.0, -0.3, 0.0, 0.5, 1.0})
    for (int i = 0; i < 8192; ++i) {
      const double u = (i / 8191.0) * 2.0 - 1.0;
      CHECK_THAT(foldShape(u, symm) - electronFold(u * 8.0 + symm), WithinAbs(0.0, 1e-12));
    }
}

TEST_CASE("PRE curve: identity at 0, second harmonic about -17 dB at 50 % and -9 dB at 100 % (the Electron's measurement)") {
  CHECK_THAT(preShape(0.37, 0.0), WithinAbs(0.37, 1e-12));
  for (auto [pre, expect] : {std::pair{0.5, -17.0}, std::pair{1.0, -9.0}}) {
    const int n = 1 << 14; std::vector<float> y(n);
    for (int i = 0; i < n; ++i) y[i] = static_cast<float>(preShape(std::sin(kTwoPi * 64.0 * i / n), pre));
    auto db = test::spectrumDb(y);
    const double h2 = test::levelAtHz(db, n, 128.0, 2);   // "sample rate" n → bin = Hz
    INFO("PRE " << pre << ": H2 " << h2 << " dB");
    CHECK(std::fabs(h2 - expect) < 1.5);
  }
}

TEST_CASE("wavefolder: FOLD 0, SYMM 0, PRE 0 passes a sine untouched below 0.96 (no folding)") {
  Wavefolder w; w.prepare(176400.0);
  Wavefolder::Params p;
  double maxErr = 0.0;
  for (int i = 0; i < 20000; ++i) {
    const double x = 0.9 * std::sin(kTwoPi * 440.0 * i / 176400.0);
    const double y = w.process(x, p);
    if (i > 4000) maxErr = std::max(maxErr, std::fabs(y - x));
  }
  CHECK(maxErr < 0.02);   // only the 5 Hz DC blocker's phase at 440 Hz
}

TEST_CASE("wavefolder feedback: 0 % is sample-identical to no delay line; 20 % at 2.9 ms changes the output") {
  Wavefolder a, b; a.prepare(176400.0); b.prepare(176400.0);
  Wavefolder::Params p0; p0.fold = 3.56;
  Wavefolder::Params p1 = p0; p1.feedback = 0.208; p1.delayMs = 2.9;
  double diff = 0.0;
  for (int i = 0; i < 20000; ++i) {
    const double x = std::sin(kTwoPi * 82.41 * i / 176400.0);
    diff = std::max(diff, std::fabs(a.process(x, p0) - b.process(x, p1)));
  }
  CHECK(diff > 0.05);
}

// ── Ripples ────────────────────────────────────────────────────────────────

// Gain at the input frequency (DFT bin), so the cells' even-order
// distortion (1 % self-modulation, as the circuit) does not read as gain.
static double sineGainDb(Ripples& f, double fs, double fin, double cutoff, double res, Ripples::Mode m, double amp = 0.2) {
  f.reset();
  const int n = static_cast<int>(fs * 0.5);
  double re = 0.0, im = 0.0; int cnt = 0;
  for (int i = 0; i < n; ++i) {
    const double y = f.process(amp * std::sin(kTwoPi * fin * i / fs), cutoff, res, m);
    if (i > n / 2) { re += y * std::cos(kTwoPi * fin * i / fs); im += y * std::sin(kTwoPi * fin * i / fs); ++cnt; }
  }
  return 20.0 * std::log10(2.0 * std::sqrt(re * re + im * im) / cnt / amp);
}

TEST_CASE("Ripples LP4: unity passband, -3 dB near cutoff... -24 dB/oct above, with a single sine") {
  Ripples f; f.prepare(176400.0);
  const double g100  = sineGainDb(f, 176400.0, 100.0,  1000.0, 0.0, Ripples::Mode::LP4);
  const double g1k   = sineGainDb(f, 176400.0, 1000.0, 1000.0, 0.0, Ripples::Mode::LP4);
  const double g2k   = sineGainDb(f, 176400.0, 2000.0, 1000.0, 0.0, Ripples::Mode::LP4);
  const double g4k   = sineGainDb(f, 176400.0, 4000.0, 1000.0, 0.0, Ripples::Mode::LP4);
  std::printf("[ripples LP4 fc 1k, res 0] 100 Hz %.2f dB, 1 kHz %.2f dB, 2 kHz %.2f dB, 4 kHz %.2f dB\n", g100, g1k, g2k, g4k);
  auto ideal = [](double f, double fc, int poles) { return -10.0 * poles * std::log10(1.0 + (f / fc) * (f / fc)); };
  CHECK(std::fabs(g100) < 0.3);
  CHECK(std::fabs(g1k - ideal(1000, 1000, 4)) < 0.6);    // −12.04 dB: four one-poles at fc
  CHECK(std::fabs(g2k - ideal(2000, 1000, 4)) < 1.0);    // −27.96
  CHECK(std::fabs(g4k - ideal(4000, 1000, 4)) < 0.5);    // −49.2
}

TEST_CASE("Ripples LP2 is 12 dB/oct, BP2 peaks near cutoff") {
  Ripples f; f.prepare(176400.0);
  const double l2 = sineGainDb(f, 176400.0, 2000.0, 1000.0, 0.0, Ripples::Mode::LP2);
  const double l4 = sineGainDb(f, 176400.0, 4000.0, 1000.0, 0.0, Ripples::Mode::LP2);
  // LP2 is trimmed to unity passband in the plugin (the hardware jack is 1.45 dB lower)
  const double lp2Trim = 0.0;
  CHECK(std::fabs(l2 - (lp2Trim - 10.0 * 2 * std::log10(5.0))) < 0.5);    // −13.98 − 1.45
  CHECK(std::fabs(l4 - (lp2Trim - 10.0 * 2 * std::log10(17.0))) < 0.5);   // −24.6 − 1.45
  const double b1 = sineGainDb(f, 176400.0, 1000.0, 1000.0, 0.0, Ripples::Mode::BP2);
  const double bLo = sineGainDb(f, 176400.0, 100.0, 1000.0, 0.0, Ripples::Mode::BP2);
  const double bHi = sineGainDb(f, 176400.0, 10000.0, 1000.0, 0.0, Ripples::Mode::BP2);
  std::printf("[ripples BP2 fc 1k] 100 Hz %.1f, 1 kHz %.1f, 10 kHz %.1f dB\n", bLo, b1, bHi);
  CHECK(b1 > bLo + 10.0);
  CHECK(b1 > bHi + 10.0);
}

TEST_CASE("Ripples resonance: a peak at the cutoff that grows with the knob, bass kept under resonance") {
  Ripples f; f.prepare(176400.0);
  const double p0 = sineGainDb(f, 176400.0, 1000.0, 1000.0, 0.0, Ripples::Mode::LP4);
  const double p5 = sineGainDb(f, 176400.0, 1000.0, 1000.0, 0.5, Ripples::Mode::LP4);
  const double p7 = sineGainDb(f, 176400.0, 1000.0, 1000.0, 0.7, Ripples::Mode::LP4);
  const double bass7 = sineGainDb(f, 176400.0, 100.0, 1000.0, 0.7, Ripples::Mode::LP4);
  std::printf("[ripples res @fc] 0 %% %.1f dB, 50 %% %.1f dB, 70 %% %.1f dB; bass at 70 %%: %.1f dB\n", p0, p5, p7, bass7);
  CHECK(p5 > p0 + 3.0);
  CHECK(p7 > p5 + 2.0);
  // Circuit model: feedforward compensation leaves about −8 dB at 70 % (a
  // Moog ladder would be at −13 dB). Hardware is reported to drop less; see README.
  CHECK(bass7 > -9.0);
}

TEST_CASE("Ripples self-oscillates above ~78 % and the whistle is a clean sine at the cutoff") {
  Ripples f; f.prepare(176400.0);
  f.reset();
  const double fs = 176400.0, fc = 1000.0;
  std::vector<float> y(1 << 17);
  // a tick to start it, then silence
  for (size_t i = 0; i < 8192 + y.size(); ++i) {
    const double x = (i == 10) ? 0.5 : 0.0;
    const double o = f.process(x, fc, 1.0, Ripples::Mode::LP4);
    if (i >= 8192) y[i - 8192] = static_cast<float>(o);
  }
  double peak = 0; for (float v : y) peak = std::max(peak, (double) std::fabs(v));
  REQUIRE(peak > 0.1);
  auto db = test::spectrumDb(y);
  const double f0 = fc;
  const double h2 = test::levelAtHz(db, fs, 2 * f0, 6), h3 = test::levelAtHz(db, fs, 3 * f0, 6);
  // find the actual peak frequency
  size_t bi = 0; for (size_t i = 1; i < db.size(); ++i) if (db[i] > db[bi]) bi = i;
  const double fpk = bi * fs / (2.0 * db.size());
  std::printf("[ripples self-osc, knob 100 %%, fc 1k] peak %.3f at %.1f Hz, H2 %.1f dB, H3 %.1f dB\n", peak, fpk, h2, h3);
  CHECK(std::fabs(fpk - fc) / fc < 0.08);
  CHECK(h2 < -30.0);
  CHECK(h3 < -30.0);
  // and below the threshold it dies
  f.reset(); double tail = 0.0;
  for (size_t i = 0; i < 100000; ++i) { const double o = f.process(i == 10 ? 0.5 : 0.0, fc, 0.6, Ripples::Mode::LP4); if (i > 90000) tail = std::max(tail, std::fabs(o)); }
  CHECK(tail < 1e-4);
}

TEST_CASE("Ripples is stable at 1x host rate with the cutoff at 20 kHz (substeps)") {
  Ripples f; f.prepare(44100.0);
  double peak = 0.0;
  for (int i = 0; i < 44100; ++i) {
    const double y = f.process(std::sin(kTwoPi * 5000.0 * i / 44100.0), 20000.0, 0.9, Ripples::Mode::LP4);
    REQUIRE(std::isfinite(y));
    peak = std::max(peak, std::fabs(y));
  }
  CHECK(peak < 5.0);
}

TEST_CASE("drive stage: 25 % is exactly tanh(x); peaks at ±tanh(1) for any drive; 0 % nearly linear") {
  for (double x = -1.0; x <= 1.0; x += 0.01) CHECK_THAT(driveStage(x, 0.25), WithinAbs(std::tanh(x), 1e-12));
  for (double d : {0.0, 0.25, 0.5, 1.0}) CHECK_THAT(driveStage(1.0, d), WithinAbs(std::tanh(1.0), 1e-12));
  double maxErr = 0.0;
  // drive 0: g = 0.5, small-signal gain 0.5·tanh(1)/tanh(0.5); the curve deviates from that line by < 8 %
  const double k0 = 0.5 * 0.7615941559557649 / std::tanh(0.5);
  for (double x = -1.0; x <= 1.0; x += 0.01) maxErr = std::max(maxErr, std::fabs(driveStage(x, 0.0) / k0 - x));
  CHECK(maxErr < 0.08);
}

// ── Envelopes ──────────────────────────────────────────────────────────────

TEST_CASE("DECAY envelope: τ = TIME/7 — level is 1/e of peak at TIME/7 after the attack, -60 dB at TIME") {
  AmpEnvelope e; e.prepare(44100.0);
  AmpEnvParams p; p.mode = EnvMode::Decay; p.timeMs = 400.0; p.curve = 0.0;
  e.trigger(p, 1.0);
  std::vector<double> l; l.reserve(44100);
  for (int i = 0; i < 44100; ++i) l.push_back(e.next());
  auto at = [&](double sec) { return l[static_cast<size_t>(sec * 44100)]; };
  const double peak = *std::max_element(l.begin(), l.end());
  CHECK(peak > 0.97);
  CHECK_THAT(at(0.002 + 0.4 / 7.0) / peak, WithinAbs(std::exp(-1.0), 0.03));
  CHECK(at(0.002 + 0.4) < 0.0015);     // −56 dB or below
}

TEST_CASE("DECAY envelope CURVE: +1 is linear to zero at TIME, -1 drops fast then tails") {
  AmpEnvelope e; e.prepare(44100.0);
  AmpEnvParams p; p.mode = EnvMode::Decay; p.timeMs = 400.0;
  p.curve = 1.0; e.trigger(p, 1.0);
  std::vector<double> l; for (int i = 0; i < 44100; ++i) l.push_back(e.next());
  const size_t i0 = static_cast<size_t>(0.002 * 44100);
  CHECK_THAT(l[i0 + static_cast<size_t>(0.2 * 44100)], WithinAbs(0.5, 0.03));   // halfway at TIME/2
  CHECK(l[i0 + static_cast<size_t>(0.4 * 44100) + 10] < 1e-3);
  e.reset(); p.curve = -1.0; e.trigger(p, 1.0);
  std::vector<double> m; for (int i = 0; i < 44100; ++i) m.push_back(e.next());
  CHECK(m[i0 + static_cast<size_t>(0.04 * 44100)] < 0.4);                        // fast drop
  CHECK(m[i0 + static_cast<size_t>(0.2 * 44100)] > 0.05);                        // audible tail
}

TEST_CASE("BOUNCE envelope: first impact at T, each bounce lower by e², stops near silence") {
  AmpEnvelope e; e.prepare(44100.0);
  AmpEnvParams p; p.mode = EnvMode::Bounce; p.bounceGrav = 0.4; p.bounceCoeff = 0.7;
  const double T = 2.0 * std::pow(0.015 / 2.0, 0.4), ee = 1.0 - 0.3 * 0.3;
  e.trigger(p, 1.0);
  // ~37 bounces at e = 0.91: total time T + 2T·e/(1−e) ≈ 6 s
  std::vector<double> l; for (int i = 0; i < 44100 * 8; ++i) l.push_back(e.next());
  auto at = [&](double sec) { return l[static_cast<size_t>(sec * 44100)]; };
  CHECK_THAT(at(0.001 + T), WithinAbs(0.0, 0.02));                // on the floor at T
  const double flight = 2.0 * ee * T;                              // first flight 2v/g, v = e g T
  CHECK_THAT(at(0.001 + T + flight / 2.0), WithinAbs(ee * ee, 0.02)); // apex height e²
  CHECK(l.back() == 0.0);
  CHECK(!e.active());
}

TEST_CASE("ADSR: sustain level held, release τ = R/7, retrigger fades 2 ms before the new attack") {
  AmpEnvelope e; e.prepare(44100.0);
  AmpEnvParams p; p.mode = EnvMode::Adsr; p.attackMs = 10.0; p.timeMs = 100.0; p.sustain = 0.6; p.releaseMs = 700.0;
  e.trigger(p, 1.0);
  std::vector<double> l; for (int i = 0; i < 44100; ++i) l.push_back(e.next());
  CHECK_THAT(l[static_cast<size_t>(0.5 * 44100)], WithinAbs(0.6, 0.01));
  e.release();
  std::vector<double> r; for (int i = 0; i < 44100; ++i) r.push_back(e.next());
  CHECK_THAT(r[static_cast<size_t>(0.1 * 44100)] / 0.6, WithinAbs(std::exp(-1.0), 0.02));
  // retrigger from an audible level: a 2 ms fade to zero first
  e.reset(); e.trigger(p, 1.0); for (int i = 0; i < 22050; ++i) e.next();
  e.trigger(p, 1.0);
  double minL = 1.0; int argmin = 0;
  for (int i = 0; i < 200; ++i) { const double v = e.next(); if (v < minL) { minL = v; argmin = i; } }
  CHECK(minL < 1e-6);
  CHECK(std::abs(argmin - 88) <= 2);   // 2 ms at 44.1 k
}

TEST_CASE("filter envelope multiplier: 2^(amt/12) at the strike, 1/e of the excess at DEC/4, exactly 1 after 2·DEC") {
  FilterEnvelope f; f.prepare(44100.0);
  f.trigger(24.0, 300.0);
  const double m0 = f.next();
  CHECK_THAT(m0, WithinAbs(4.0, 1e-6));
  for (int i = 1; i < static_cast<int>(0.075 * 44100); ++i) f.next();
  CHECK_THAT((f.next() - 1.0) / 3.0, WithinAbs(std::exp(-1.0), 0.01));
  for (int i = 0; i < 44100; ++i) f.next();
  CHECK(f.next() == 1.0);
  f.trigger(0.3, 300.0);
  CHECK(f.next() == 1.0);   // |amt| < 0.5 st disables it
}

// ── Voice ──────────────────────────────────────────────────────────────────

TEST_CASE("voice: note on makes sound at the right pitch, note off (ADSR) releases to silence; velocity scales level") {
  Voice v; v.prepare(44100.0, 4);
  VoiceParams p; p.morph = 2.0; p.env.mode = EnvMode::Adsr; p.env.attackMs = 2.0; p.env.sustain = 1.0; p.env.releaseMs = 50.0;
  v.setParams(p);
  v.noteOn(69, 1.0);
  std::vector<float> x(44100);
  run(v, x);
  std::vector<float> tail(x.begin() + 8192, x.begin() + 8192 + (1 << 15));
  auto db = test::spectrumDb(tail);
  size_t bi = 0; for (size_t i = 1; i < db.size(); ++i) if (db[i] > db[bi]) bi = i;
  const double f0 = bi * 44100.0 / (2.0 * db.size());
  CHECK(std::fabs(f0 - 440.0) < 2.0);
  double rmsFull = 0; for (float s : tail) rmsFull += s * s; rmsFull = std::sqrt(rmsFull / tail.size());
  CHECK(rmsFull > 0.05);
  v.noteOff();
  std::vector<float> y(44100);
  run(v, y);
  double late = 0; for (size_t i = 22050; i < y.size(); ++i) late = std::max(late, (double) std::fabs(y[i]));
  CHECK(late < 1e-4);
  CHECK(v.silent());
  // velocity
  Voice w; w.prepare(44100.0, 4); w.setParams(p); w.noteOn(69, 0.5);
  std::vector<float> z(44100); run(w, z);
  double rmsHalf = 0; for (size_t i = 8192; i < 8192 + (1 << 15); ++i) rmsHalf += z[i] * z[i]; rmsHalf = std::sqrt(rmsHalf / (1 << 15));
  CHECK_THAT(rmsHalf / rmsFull, WithinAbs(0.1 + 0.9 * 0.5, 0.03));
}

TEST_CASE("voice null tests: FOLD 0 / PRE 0 / cutoff max / res 0 / drive 0 is the oscillator within 1 dB; key follow at C4 is neutral") {
  Voice v; v.prepare(44100.0, 4);
  VoiceParams p; p.morph = 2.0; p.fmIndex = 0.0; p.drive = 0.0; p.env.mode = EnvMode::Adsr; p.env.sustain = 1.0;
  p.cutoffHz = 20000.0; p.master = 1.0;
  v.setParams(p); v.noteOn(60, 1.0);
  std::vector<float> x(44100); run(v, x);
  std::vector<float> tail(x.begin() + 8192, x.begin() + 8192 + (1 << 15));
  auto db = test::spectrumDb(tail);
  // saw harmonics 1..10 within 1 dB of 1/k (the 20 kHz Ripples at res 0 is flat to 5 kHz within ~0.5 dB)
  for (int k = 2; k <= 10; ++k) {
    const double rel = test::levelAtHz(db, 44100.0, 261.63 * k) - test::levelAtHz(db, 44100.0, 261.63);
    INFO("H" << k << " rel " << rel << " dB (ideal " << -20 * std::log10(k) << ")");
    CHECK(std::fabs(rel + 20 * std::log10(k)) < 1.0);
  }
}

TEST_CASE("voice: finite and bounded across extreme settings") {
  for (int os : {1, 4})
  for (int mode : {0, 1, 2})
  for (double fold : {0.0, 5.0})
  for (double res : {0.0, 1.0}) {
    Voice v; v.prepare(44100.0, os);
    VoiceParams p; p.morph = 2.5; p.fmIndex = 12.0; p.timbre = 5.0; p.fold.fold = fold; p.fold.feedback = 0.3;
    p.fold.pre = 1.0; p.fold.symm = 1.0; p.drive = 1.0; p.resonance = res; p.cutoffHz = 300.0;
    p.filterMode = static_cast<Ripples::Mode>(mode); p.env.mode = EnvMode::Decay; p.env.timeMs = 1000.0;
    p.filterEnvSemis = 48.0; p.pitchEnvSemis = -24.0;
    v.setParams(p); v.noteOn(36, 1.0);
    std::vector<float> x(20000); run(v, x, 128);
    double peak = 0; for (float s : x) { REQUIRE(std::isfinite(s)); peak = std::max(peak, (double) std::fabs(s)); }
    CHECK(peak < 4.0);
  }
}
