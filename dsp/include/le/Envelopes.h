#pragma once
// Envelopes, as per-sample generators at the host rate.
//
// AmpEnvelope — the Electron's strikeGain automation, made exact:
//   restart:  if the envelope is audible, hold and fade linearly to 0 over
//             2 ms before the new attack (the Electron's click guard). From
//             silence the attack starts at once (the Electron always waited
//             the 2 ms; that was a 2 ms delay on every hit, not a sound).
//   DECAY:    attack = RC towards peak, τ = 0.5 ms, for 2 ms; then decay to
//             −80 dB over TIME: CURVE 0 → RC with τ = TIME/7; CURVE ≠ 0 → the
//             blended shape evaluated per sample (see shapedDecay).
//   BOUNCE:   Peaks' bouncing ball, analytic: 1 ms rise, drop h = 1 − ½gτ²
//             with g = 2/T², T = 2·(0.015/2)^GRAV; then flights v·τ − ½gτ²
//             with v ← e·v, e = 1 − (1 − k)²; stops at h_max < 0.001,
//             flight < 0.5 ms or 12 s.
//   ADSR:     attack RC τ = A/7 for A; decay to SUSTAIN over TIME with the
//             CURVE shape (baseA 4, τ = TIME/4); hold; release RC τ = R/7.
//   In DECAY and BOUNCE the gate-off does nothing, as in the Electron.
//
// FilterEnvelope — cutoff multiplier 1 + (2^(AMT/12) − 1)·e^(−t/τ), τ = DEC/4,
//   forced to 1 after 2·DEC. |AMT| < 0.5 st disables it.
// PitchEnvelope — AMT semitones · e^(−t/τ), τ = DEC/4. Applied in the log
//   domain on top of glide (the Electron ran it in hertz, on the carrier
//   alone, and suspended glide while it ran).

#include <cmath>
#include "Common.h"

namespace le {

enum class EnvMode : int { Decay = 0, Bounce = 1, Adsr = 2 };

struct AmpEnvParams {
  EnvMode mode = EnvMode::Decay;
  double timeMs = 400.0;      // DECAY time / ADSR decay time (50..1000)
  double curve = 0.0;         // −1..1
  double bounceGrav = 0.4;    // 0.01..1
  double bounceCoeff = 0.7;   // 0..0.98
  double attackMs = 2.0;      // ADSR (2..4000)
  double sustain = 0.6;       // ADSR 0..1
  double releaseMs = 400.0;   // ADSR (10..5000)
};

// CURVE shape over u = 0..1, from 1 to 0 (Electron _shapedDecay).
inline double shapedDecay(double u, double c, double baseA) {
  const double ea = std::exp(-baseA);
  const double rc = (std::exp(-baseA * u) - ea) / (1.0 - ea);
  if (c > 0.0) return (1.0 - c) * rc + c * (1.0 - u);
  return (1.0 + c) * rc + (-c) * (0.8 * std::exp(-25.0 * u) + 0.2 * (1.0 - u));
}

class AmpEnvelope {
public:
  void prepare(double rate) { sr_ = rate; dt_ = 1.0 / rate; reset(); }
  void reset() { stage_ = Stage::Idle; level_ = 0.0; }

  // Strike. `peak` is the velocity scaling (0..1).
  void trigger(const AmpEnvParams& p, double peak) {
    p_ = p; peak_ = peak;
    if (level_ > 1e-4) { stage_ = Stage::Fade; fadeFrom_ = level_; t_ = 0.0; }
    else beginAttack();
  }
  void release() {
    if (p_.mode != EnvMode::Adsr) return;
    if (stage_ == Stage::Idle) return;
    // Set here, not only when the decay starts: a key let go during the attack
    // (or the 2 ms retrigger fade) must still fall, at this note's release time.
    releaseCoeff_ = onePoleCoeff(std::max(0.001, p_.releaseMs * 0.001) / 7.0, sr_);
    stage_ = Stage::Release; from_ = level_; t_ = 0.0;
  }
  bool active() const { return stage_ != Stage::Idle; }
  double level() const { return level_; }

  inline double next() {
    switch (stage_) {
      case Stage::Idle: return 0.0;
      case Stage::Fade: {
        t_ += dt_;
        level_ = fadeFrom_ * std::max(0.0, 1.0 - t_ / 0.002);
        if (t_ >= 0.002) { level_ = 0.0; beginAttack(); }
        return level_;
      }
      case Stage::Attack: {
        level_ += (peak_ - level_) * attackCoeff_;
        t_ += dt_;
        if (t_ >= attackDur_) beginDecay();
        return level_;
      }
      case Stage::Decay: {
        t_ += dt_;
        if (p_.curve == 0.0) {
          // CURVE 0: the classic RC (setTargetAtTime)
          level_ += (to_ - level_) * decayCoeff_;
          if (p_.mode == EnvMode::Adsr) {
            if (t_ >= decayDur_ * 1.75) stage_ = Stage::Sustain;   // within 0.1 % of sustain
          } else if (level_ < 1.2e-4) { level_ = 0.0; stage_ = Stage::Idle; }
        } else {
          const double u = std::min(1.0, t_ / decayDur_);
          level_ = to_ + (from_ - to_) * shapedDecay(u, p_.curve, baseA_);
          if (t_ >= decayDur_) { level_ = to_; afterDecay(); }
        }
        return level_;
      }
      case Stage::Sustain:
        // CURVE 0 arrives within 0.1 % of the sustain level; finish the approach
        // here so SUSTAIN 0 % really reaches silence instead of holding the remainder.
        if (level_ != to_) { level_ += (to_ - level_) * decayCoeff_; if (std::fabs(level_ - to_) < 1e-7) level_ = to_; }
        return level_;
      case Stage::Release: {
        level_ += (0.0001 - level_) * releaseCoeff_;
        if (level_ < 1.2e-4) { level_ = 0.0; stage_ = Stage::Idle; }
        return level_;
      }
      case Stage::Bounce: {
        t_ += dt_;
        level_ = bounceHeight(t_) * peak_;
        if (bounceDone_) { level_ = 0.0; stage_ = Stage::Idle; }
        return level_;
      }
    }
    return 0.0;
  }

private:
  enum class Stage { Idle, Fade, Attack, Decay, Sustain, Release, Bounce };

  void beginAttack() {
    t_ = 0.0;
    if (p_.mode == EnvMode::Bounce) {
      // Ball physics, set up once per hit
      const double gp = clamp(p_.bounceGrav, 0.0, 1.0), k = clamp(p_.bounceCoeff, 0.0, 0.99);
      bT_ = 2.0 * std::pow(0.015 / 2.0, gp);
      bG_ = 2.0 / (bT_ * bT_);
      bE_ = 1.0 - (1.0 - k) * (1.0 - k);
      bV_ = bE_ * bG_ * bT_;          // speed after the first impact
      bSegStart_ = 0.001 + bT_;       // the drop ends here
      bFlight_ = 2.0 * bV_ / bG_;
      bN_ = 0; bounceDone_ = false;
      stage_ = Stage::Bounce;
      return;
    }
    if (p_.mode == EnvMode::Adsr) {
      attackDur_ = std::max(0.002, p_.attackMs * 0.001);
      attackCoeff_ = onePoleCoeff(std::max(attackDur_ / 7.0, 0.0002), sr_);
    } else {
      attackDur_ = 0.002;
      attackCoeff_ = onePoleCoeff(0.0005, sr_);
    }
    stage_ = Stage::Attack;
  }

  void beginDecay() {
    t_ = 0.0;
    from_ = level_;
    decayDur_ = std::max(0.001, p_.timeMs * 0.001);
    if (p_.mode == EnvMode::Adsr) {
      to_ = std::max(0.0, p_.sustain * peak_);     // SUSTAIN 0 % is silence, not -60 dB
      baseA_ = 4.0;
      decayCoeff_ = onePoleCoeff(decayDur_ / 4.0, sr_);
    } else {
      to_ = 0.0001;
      baseA_ = 7.0;
      decayCoeff_ = onePoleCoeff(decayDur_ / 7.0, sr_);
    }
    releaseCoeff_ = onePoleCoeff(std::max(0.001, p_.releaseMs * 0.001) / 7.0, sr_);
    stage_ = Stage::Decay;
  }

  void afterDecay() {
    if (p_.mode == EnvMode::Adsr) stage_ = Stage::Sustain;
    else { level_ = 0.0; stage_ = Stage::Idle; }
  }

  // Height of the ball at time t since the trigger (unit peak).
  double bounceHeight(double t) {
    if (t < 0.001) return t / 0.001;                     // 1 ms rise
    const double tau0 = t - 0.001;
    if (tau0 < bT_) return std::max(0.0, 1.0 - 0.5 * bG_ * tau0 * tau0);
    // flights
    while (true) {
      const double hMax = bV_ * bV_ / (2.0 * bG_);
      if (hMax < 0.001 || bFlight_ < 0.0005 || bSegStart_ > 12.0) { bounceDone_ = true; return 0.0; }
      if (t < bSegStart_ + bFlight_) {
        const double tau = t - bSegStart_;
        return std::max(0.0, bV_ * tau - 0.5 * bG_ * tau * tau);
      }
      bSegStart_ += bFlight_;
      bV_ *= bE_;
      bFlight_ = 2.0 * bV_ / bG_;
      if (++bN_ >= 64) { bounceDone_ = true; return 0.0; }
    }
  }

  double sr_ = 44100.0, dt_ = 1.0 / 44100.0;
  AmpEnvParams p_;
  Stage stage_ = Stage::Idle;
  double level_ = 0.0, peak_ = 1.0, t_ = 0.0, fadeFrom_ = 0.0;
  double attackDur_ = 0.002, attackCoeff_ = 0.0;
  double from_ = 1.0, to_ = 0.0, decayDur_ = 0.4, decayCoeff_ = 0.0, baseA_ = 7.0, releaseCoeff_ = 0.0;
  // bounce
  double bT_ = 0.1, bG_ = 200.0, bE_ = 0.9, bV_ = 0.0, bSegStart_ = 0.0, bFlight_ = 0.0;
  int bN_ = 0; bool bounceDone_ = false;
};

class FilterEnvelope {
public:
  void prepare(double rate) { dt_ = 1.0 / rate; reset(); }
  void reset() { active_ = false; }
  void trigger(double amtSemis, double decMs) {
    startMul_ = std::fabs(amtSemis) < 0.5 ? 1.0 : std::exp2(amtSemis / 12.0);
    tau_ = std::max(0.001, decMs * 0.001) / 4.0;
    end_ = decMs * 2.0 * 0.001;
    t_ = 0.0; active_ = startMul_ != 1.0;
  }
  inline double next() {
    if (!active_) return 1.0;
    const double m = 1.0 + (startMul_ - 1.0) * std::exp(-t_ / tau_);
    t_ += dt_;
    if (t_ >= end_) { active_ = false; return 1.0; }
    return m;
  }
private:
  double dt_ = 1.0 / 44100.0, startMul_ = 1.0, tau_ = 0.075, end_ = 0.6, t_ = 0.0;
  bool active_ = false;
};

class PitchEnvelope {
public:
  void prepare(double rate) { dt_ = 1.0 / rate; reset(); }
  void reset() { active_ = false; }
  void trigger(double amtSemis, double decMs) {
    amt_ = amtSemis; tau_ = std::max(0.001, decMs * 0.001) / 4.0; t_ = 0.0;
    active_ = std::fabs(amtSemis) > 0.01;
  }
  // semitones to add to the note
  inline double next() {
    if (!active_) return 0.0;
    const double s = amt_ * std::exp(-t_ / tau_);
    t_ += dt_;
    if (std::fabs(s) < 0.001) { active_ = false; return 0.0; }
    return s;
  }
private:
  double dt_ = 1.0 / 44100.0, amt_ = 0.0, tau_ = 0.015, t_ = 0.0;
  bool active_ = false;
};

} // namespace le
