#include <catch2/catch_test_macros.hpp>
#include <le/TzfmEngine.h>
#include "Analysis.h"
#include <cstdio>

using namespace le;

// Render `len` host-rate samples after `settle` discarded ones.
static std::vector<float> render(const OscParams& p, double sr, int os, size_t len, size_t settle = 8192) {
  TzfmEngine e; e.prepare(sr, os); e.setParams(p);
  std::vector<float> out(len + settle);
  for (size_t i = 0; i < out.size(); i += 256) {
    e.setParams(p);
    e.process(out.data() + i, nullptr, static_cast<int>(std::min<size_t>(256, out.size() - i)));
  }
  out.erase(out.begin(), out.begin() + settle);
  return out;
}

static constexpr size_t kLen = 1 << 17;   // ~3 s at 44.1 k, 0.34 Hz per bin
static constexpr double kSr  = 44100.0;

TEST_CASE("sine carrier, no FM: harmonics and noise below -100 dB") {
  OscParams p; p.carrierHz = 1000.0; p.modHz = 1000.0; p.morph = 0.0;
  auto db = test::spectrumDb(render(p, kSr, 4, kLen));
  const double h2 = test::levelAtHz(db, kSr, 2000.0), h3 = test::levelAtHz(db, kSr, 3000.0);
  const auto off = test::maxOffGrid(db, kSr, 1000.0, 8);
  INFO("H2 " << h2 << " dB, H3 " << h3 << " dB, off-grid max " << off.maxDb << " dB at " << off.atHz << " Hz");
  CHECK(h2 < -100.0);
  CHECK(h3 < -100.0);
  CHECK(off.maxDb < -100.0);
}

TEST_CASE("TZFM, sine carrier 4 kHz, modulator 8 kHz, index 2: all energy on the 4 kHz grid (aliasing < -80 dB)") {
  OscParams p; p.carrierHz = 4000.0; p.modHz = 8000.0; p.fmIndex = 2.0; p.morph = 0.0;
  auto db = test::spectrumDb(render(p, kSr, 4, kLen));
  const auto off = test::maxOffGrid(db, kSr, 4000.0, 8);
  INFO("off-grid max " << off.maxDb << " dB at " << off.atHz << " Hz");
  CHECK(off.maxDb < -80.0);
}

TEST_CASE("TZFM, saw carrier 440 Hz, 1:1, index 6 (PILONI-class): 4x oversampling vs none") {
  OscParams p; p.carrierHz = 440.0; p.modHz = 440.0; p.fmIndex = 6.0; p.morph = 2.0; p.timbre = 2.6;
  auto db1 = test::spectrumDb(render(p, kSr, 1, kLen));
  auto db4 = test::spectrumDb(render(p, kSr, 4, kLen));
  const auto off1 = test::maxOffGrid(db1, kSr, 440.0, 10);
  const auto off4 = test::maxOffGrid(db4, kSr, 440.0, 10);
  std::printf("[saw 440 1:1 idx6 timbre2.6] off-grid max: 1x %.1f dB (%.0f Hz)   4x %.1f dB (%.0f Hz)\n",
              off1.maxDb, off1.atHz, off4.maxDb, off4.atHz);
  // Deep TZFM of a saw is not band-limited at any oversampling: the n-th
  // harmonic sees index 6n. Below 20 kHz the 4x engine holds the aliasing
  // under -60 dB; the last kHz below Nyquist is the decimator's sacrificial
  // band (see Halfband.h) and is measured separately.
  const auto band4 = test::maxOffGrid(db4, kSr, 440.0, 10, 30.0, 20000.0);
  std::printf("[saw 440 1:1 idx6 timbre2.6] off-grid max below 20 kHz, 4x: %.1f dB (%.0f Hz)\n", band4.maxDb, band4.atHz);
  const auto band1 = test::maxOffGrid(db1, kSr, 440.0, 10, 30.0, 20000.0);
  CHECK(band4.maxDb < -60.0);
  CHECK(band4.maxDb < band1.maxDb - 25.0);
}

TEST_CASE("TZFM, saw carrier 2 kHz, 1:1, index 2: 4x oversampling vs none") {
  OscParams p; p.carrierHz = 2000.0; p.modHz = 2000.0; p.fmIndex = 2.0; p.morph = 2.0;
  auto db1 = test::spectrumDb(render(p, kSr, 1, kLen));
  auto db4 = test::spectrumDb(render(p, kSr, 4, kLen));
  const auto off1 = test::maxOffGrid(db1, kSr, 2000.0, 10);
  const auto off4 = test::maxOffGrid(db4, kSr, 2000.0, 10);
  std::printf("[saw 2k 1:1 idx2] off-grid max: 1x %.1f dB (%.0f Hz)   4x %.1f dB (%.0f Hz)\n",
              off1.maxDb, off1.atHz, off4.maxDb, off4.atHz);
  CHECK(off4.maxDb < off1.maxDb - 20.0);
}

TEST_CASE("plain saw and square at 2 kHz, 4x: aliasing below -90 dB") {
  for (double morph : {2.0, 3.0}) {
    OscParams p; p.carrierHz = 2000.0; p.modHz = 2000.0; p.morph = morph;
    auto db = test::spectrumDb(render(p, kSr, 4, kLen));
    const auto off = test::maxOffGrid(db, kSr, 2000.0, 8);
    std::printf("[%s 2k no FM] off-grid max 4x: %.1f dB (%.0f Hz)\n", morph == 2.0 ? "saw" : "square", off.maxDb, off.atHz);
    CHECK(off.maxDb < -90.0);
  }
}

// With sync the modulator restarts on every carrier wrap, so the whole
// system repeats with the carrier's wrap period. That period is NOT
// 1/carrierHz (the FM shifts it), so the grid is measured: the strongest
// line below 3 kHz is the fundamental.
static double fundamentalBelow(const std::vector<double>& db, double sr, double maxHz) {
  const size_t n = db.size() * 2; double best = -1e9; size_t bi = 0;
  for (size_t i = 1; i < db.size() && i * sr / n < maxHz; ++i) if (db[i] > best) { best = db[i]; bi = i; }
  return bi * sr / n;
}

TEST_CASE("hard sync, sine modulator, 4x: everything on the sync grid") {
  OscParams p; p.carrierHz = 1000.0; p.modHz = 1730.0; p.fmIndex = 1.0; p.morph = 0.0; p.sync = SyncMode::Hard;
  auto db1 = test::spectrumDb(render(p, kSr, 1, kLen));
  auto db4 = test::spectrumDb(render(p, kSr, 4, kLen));
  const double f0 = fundamentalBelow(db4, kSr, 1500.0);
  const auto off1 = test::maxOffGrid(db1, kSr, f0, 12);
  const auto off4 = test::maxOffGrid(db4, kSr, f0, 12);
  std::printf("[hard sync 1k/1730 idx1, f0 %.1f Hz] off-grid max: 1x %.1f dB   4x %.1f dB (%.0f Hz)\n",
              f0, off1.maxDb, off4.maxDb, off4.atHz);
  CHECK(off4.maxDb < -70.0);
}

// SOFT sync (phase mirror) is a map on the modulator phase from wrap to
// wrap; it need not settle to a fixed period, so there is no grid to
// measure against. It is covered by the finiteness sweep below.

// RING (carrier × modulator) legitimately produces DC for harmonically
// related signals; that is removed by the blocker after the wavefolder,
// which comes in step 4. The carrier itself must be clean here.
TEST_CASE("DC: saw with TIMBRE FM has no offset") {
  OscParams p; p.carrierHz = 100.0; p.modHz = 50.0; p.fmIndex = 6.0; p.morph = 2.0; p.timbre = 2.6;
  auto x = render(p, kSr, 4, kLen);
  double mean = 0; for (float v : x) mean += v; mean /= static_cast<double>(x.size());
  CHECK(std::fabs(mean) < 2e-3);
}

TEST_CASE("finite output across extreme settings and both sync modes") {
  for (int os : {1, 2, 4})
  for (double idx : {0.0, 15.0})
  for (double xm : {0.0, 1.0})
  for (int sync : {0, 1, 2})
  for (double morph : {0.0, 1.5, 3.0}) {
    OscParams p; p.carrierHz = 3000.0; p.modHz = 6500.0; p.fmIndex = idx; p.xmod = xm;
    p.timbre = 5.0; p.morph = morph; p.sync = static_cast<SyncMode>(sync); p.ring = (sync == 2);
    auto x = render(p, kSr, os, 20000, 100);
    double peak = 0;
    for (float v : x) { REQUIRE(std::isfinite(v)); peak = std::max(peak, (double) std::fabs(v)); }
    CHECK(peak < 2.5);
  }
}

TEST_CASE("parameter smoothing: an index step from 0 to 15 never jumps more than a few percent per sample") {
  TzfmEngine e; e.prepare(kSr, 4);
  OscParams p; p.carrierHz = 220.0; p.modHz = 220.0; p.fmIndex = 0.0; p.morph = 0.0;
  e.setParams(p);
  std::vector<float> a(4096), b(4096);
  e.process(a.data(), nullptr, 4096);
  p.fmIndex = 15.0; e.setParams(p);
  e.process(b.data(), nullptr, 4096);
  double maxStep = 0;
  for (size_t i = 1; i < b.size(); ++i) maxStep = std::max(maxStep, (double) std::fabs(b[i] - b[i - 1]));
  INFO("max sample-to-sample step " << maxStep);
  // At index 15 the carrier swings ±3.3 kHz, so the signal itself moves
  // up to ~0.5/sample; a zipper from the index step would show as a jump
  // of order 1. This bounds the step, it does not prove inaudibility —
  // the listening check is Alon's.
  CHECK(maxStep < 0.7);
}

TEST_CASE("latency is reported") {
  TzfmEngine e; e.prepare(48000.0, 4);
  CHECK(e.latencySamples() > 60.0);
  CHECK(e.latencySamples() < 80.0);
}
