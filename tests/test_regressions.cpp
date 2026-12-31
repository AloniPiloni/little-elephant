// Bugs found in review (Dec 2026), each pinned by a test so it cannot come back.
#include <catch2/catch_test_macros.hpp>
#include <le/Envelopes.h>
#include <le/Ripples.h>
#include <cmath>

using namespace le;

TEST_CASE("ADSR: a key released during the attack still falls to silence, at this note's release time") {
  AmpEnvelope e; e.prepare(48000.0);
  AmpEnvParams p; p.mode = EnvMode::Adsr; p.attackMs = 4000.0; p.releaseMs = 100.0; p.sustain = 0.6;
  e.trigger(p, 1.0);                                    // the first note after start-up
  double level = 0.0;
  for (int i = 0; i < 9600; ++i) level = e.next();      // 200 ms into a 4 s attack
  const double atRelease = level;
  REQUIRE(atRelease > 0.1);
  e.release();
  for (int i = 0; i < 4800; ++i) level = e.next();      // one release time later
  CHECK(level < atRelease * 0.01);
  for (int i = 0; i < 48000; ++i) level = e.next();
  CHECK(level == 0.0);
  CHECK_FALSE(e.active());

  // A second note with a much longer release must not inherit the first one's.
  p.releaseMs = 2000.0; e.trigger(p, 1.0);
  for (int i = 0; i < 9600; ++i) level = e.next();
  const double atRelease2 = e.level();
  e.release();
  for (int i = 0; i < 4800; ++i) level = e.next();      // 100 ms into a 2 s release: still well up
  CHECK(level > atRelease2 * 0.5);
}

TEST_CASE("ADSR: SUSTAIN 0 % holds at silence, for CURVE 0 and for a shaped decay") {
  for (double curve : {0.0, 0.5}) {
    AmpEnvelope e; e.prepare(48000.0);
    AmpEnvParams p; p.mode = EnvMode::Adsr; p.attackMs = 2.0; p.timeMs = 200.0; p.sustain = 0.0; p.curve = curve;
    e.trigger(p, 1.0);
    double level = 1.0;
    for (int i = 0; i < 48000 * 2; ++i) level = e.next();   // key still held, 2 s in
    INFO("curve " << curve << ", held level " << level);
    CHECK(level < 1e-6);                                      // below -120 dB (it used to hold at -60 dB)
  }
}

TEST_CASE("Ripples: no numerical ringing at 1x and 2x with the cutoff at the top (RESONANCE 70 %, below self-oscillation)") {
  // An accurate reference (768 kHz) is silent half a second after a click at this
  // setting. The 1x and 2x rates must be too.
  for (double rate : {44100.0, 48000.0, 88200.0, 96000.0, 192000.0, 768000.0}) {
    Ripples f; f.prepare(rate);
    const int n = static_cast<int>(rate * 0.5);
    double latePeak = 0.0;
    for (int i = 0; i < n; ++i) {
      const double y = f.process(i == 0 ? 1e-3 : 0.0, 20000.0, 0.7, Ripples::Mode::LP4);
      if (i > n / 2) latePeak = std::max(latePeak, std::fabs(y));
    }
    INFO("rate " << rate << ", late peak " << latePeak);
    CHECK(latePeak < 1e-6);
  }
}
