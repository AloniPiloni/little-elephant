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

// ── Dec 2026 quality batch ───────────────────────────────────────────────────
#include <le/Voice.h>
#include <le/Timbre.h>
#include <vector>
#include <algorithm>

namespace {
struct Run { std::vector<float> x; double maxStep(size_t a, size_t b) const { double m = 0; for (size_t i = std::max<size_t>(a, 1); i < b && i < x.size(); ++i) m = std::max(m, std::fabs(double(x[i]) - x[i - 1])); return m; }
             double rmsDb(size_t a, size_t b) const { double e = 0; for (size_t i = a; i < b; ++i) e += double(x[i]) * x[i]; return 10 * std::log10(e / double(b - a) + 1e-30); } };
// Hold a note, call `at(voice, params)` once at sample `when`, render `len` samples in 32-sample blocks.
template <class F> Run render(le::VoiceParams p, int os, size_t len, size_t when, F at, int note = 45) {
  le::Voice v; v.prepare(48000.0, os, 99u); v.setParams(p); v.noteOn(note, 0.9);
  Run r; r.x.resize(len);
  for (size_t i = 0; i < len; i += 32) { if (i == when) at(v, p); v.setParams(p); v.process(r.x.data() + i, 32); }
  return r;
}
le::VoiceParams sineHeld() { le::VoiceParams p; p.morph = 0.0; p.env.mode = le::EnvMode::Adsr; p.env.sustain = 1.0; p.env.attackMs = 2.0; p.cutoffHz = 20000.0; return p; }
}

TEST_CASE("8x and 16x: the same note at the same level as 4x; above 768 kHz inside, the factor steps down") {
  le::VoiceParams p = sineHeld(); p.morph = 2.0;   // saw
  const size_t len = 48000;
  const double ref = render(p, 4, len, len, [](le::Voice&, le::VoiceParams&) {}).rmsDb(24000, len);
  for (int os : {8, 16}) {
    const double l = render(p, os, len, len, [](le::Voice&, le::VoiceParams&) {}).rmsDb(24000, len);
    INFO(os << "x level " << l << " dB, 4x " << ref << " dB");
    CHECK(std::fabs(l - ref) < 0.1);
  }
  le::Voice v; v.prepare(48000.0, 16); CHECK(v.oversampling() == 16);
  v.prepare(96000.0, 16);  CHECK(v.oversampling() == 8);
  v.prepare(192000.0, 16); CHECK(v.oversampling() == 4);
}

TEST_CASE("TIMBRE fades in from zero: no step where the folder switches on") {
  for (double x : {-0.95, -0.4, 0.3, 0.9, 1.0}) {
    CHECK(le::timbreFold(x, 0.0) == x);
    CHECK(std::fabs(le::timbreFold(x, 1e-5) - x) < 1e-4);
    CHECK(std::fabs(le::timbreFold(x, 0.00999) - le::timbreFold(x, 0.01)) < 1e-4);
  }
}

TEST_CASE("DUST is as loud at 1x, 4x and 16x") {
  le::VoiceParams p = sineHeld(); p.carrier = le::CarrierMode::Pluck; p.ks.dust = 0.6; p.ks.damp = 0.3; p.ks.excite = 0.0;
  const size_t len = 48000 * 4;
  double lo = 1e9, hi = -1e9;
  for (int os : {1, 4, 16}) { const double l = render(p, os, len, len, [](le::Voice&, le::VoiceParams&) {}).rmsDb(48000 * 2, len); INFO(os << "x: " << l << " dB"); lo = std::min(lo, l); hi = std::max(hi, l); }
  CHECK(hi - lo < 3.0);     // it was 12 dB quieter at 4x than at 1x
}

TEST_CASE("switches under a held note: the output dips to silence, the switch happens there, nothing jumps") {
  const size_t len = 9600, when = 4800;   // 48 kHz: switch at 100 ms
  le::VoiceParams p = sineHeld();
  const double steady = render(p, 4, len, len, [](le::Voice&, le::VoiceParams&) {}).maxStep(2400, len);
  auto check = [&](const char* what, auto change) {
    const Run r = render(p, 4, len, when, change);
    const size_t d = when + 40;   // the decimator's delay, with margin
    double quietest = 1e9; size_t qi = d; for (size_t i = d; i < d + 240; ++i) if (std::fabs(double(r.x[i])) < quietest) { quietest = std::fabs(double(r.x[i])); qi = i; }
    // Steps are judged on the way down to the dip: after it, the new sound has its own edges (a supersaw's, say).
    INFO(what << ": biggest step on the way down " << r.maxStep(when, qi + 1) << " (steady " << steady << "), quietest sample " << quietest);
    CHECK(quietest < 1e-4);                                   // it really went through silence
    CHECK(r.rmsDb(len - 1200, len) > -40.0);                  // and came back
    CHECK(r.maxStep(when, qi + 1) < steady * 2.5);            // with no jump on the way
  };
  check("filter mode", [](le::Voice&, le::VoiceParams& q) { q.filterMode = le::Ripples::Mode::LP2; });
  check("ring",        [](le::Voice&, le::VoiceParams& q) { q.ring = true; });
  check("carrier",     [](le::Voice&, le::VoiceParams& q) { q.carrier = le::CarrierMode::SuperSaw; });
  // DRIVE and OUT jumps are smoothed over about 5 ms: no step bigger than a few times the steady signal's own.
  const Run dr = render(p, 4, len, when, [](le::Voice&, le::VoiceParams& q) { q.drive = 1.0; q.master = 0.2; });
  INFO("drive/out jump: biggest step " << dr.maxStep(when, when + 960) << ", steady " << steady);
  CHECK(dr.maxStep(when, when + 960) < steady * 4.0);
}

TEST_CASE("retrigger over a sounding note: the phase reset waits for the 2 ms fade, so there is no click") {
  le::VoiceParams p = sineHeld(); p.retrig = true;
  const size_t len = 9600, when = 4816;
  const double steady = render(p, 4, len, len, [](le::Voice&, le::VoiceParams&) {}).maxStep(2400, len);
  // an octave up, so the reset lands on a different phase than the note it replaces
  const Run r = render(p, 4, len, when, [](le::Voice& v, le::VoiceParams&) { v.noteOn(57, 0.9); });
  INFO("biggest step around the retrigger " << r.maxStep(when, when + 480) << ", steady " << steady);
  CHECK(r.maxStep(when, when + 480) < steady * 2.5);
}
