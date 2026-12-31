#pragma once
// The Little Elephant — TZFM complex oscillator core.
//
// Runs at the OVERSAMPLED rate (see TzfmEngine). One call to process()
// produces one oversampled sample of carrier and modulator. The engine
// decimates.
//
// Signal flow per sample (same topology as the Electron Elephant):
//
//   prevCar (clamped ±1) --x-mod--> modulator frequency
//   modulator: sine -> TIMBRE fold
//   FM: linear through-zero, deviation = (index + boost) × modHz × mod
//   carrier phase runs forward or backward; |instantaneous freq| clamped
//     to the oversampled Nyquist
//   carrier shape: MORPH SIN→TRI→SAW→SQR from one phase accumulator,
//     4-point polyBLEP (saw, square) / polyBLAMP (triangle)
//   sync: a forward carrier wrap restarts (HARD) or mirrors (SOFT) the
//     modulator with sub-sample timing; the modulator's step and slope
//     discontinuity get a 4-point BLEP/BLAMP via a 2-sample output delay
//   5 Hz DC blocker on the carrier, then RING (carrier × modulator)
//
// What is deliberately NOT here: pitch envelope, LFOs, velocity. Those
// produce the per-block frequency/index targets in the Voice; this class
// smooths them (5 ms on index/timbre/morph/x-mod) so a block-rate change
// never zippers. GLIDE lives here, because it IS the pitch smoother.

#include <cmath>
#include <array>
#include "Common.h"
#include "PolyBlep.h"
#include "Smoother.h"
#include "Timbre.h"
#include "Shapes.h"
#include "SuperSaw.h"
#include "KsString.h"

// The supersaw folds a negative (through-zero) frequency back to positive, as the
// Electron does. Building with -DLE_SSAW_SIGNED lets the seven saws run backwards
// instead. It is an A/B option waiting for a listening decision, not the default.
#ifdef LE_SSAW_SIGNED
#define LE_SSAW_FREQ(f) (f)
#else
#define LE_SSAW_FREQ(f) std::fabs(f)
#endif

namespace le {

enum class SyncMode : int { Off = 0, Hard = 1, Soft = 2 };
enum class CarrierMode : int { Morph = 0, SuperSaw = 1, Pluck = 2 };

struct OscParams {
  double carrierHz = 82.41;   // final carrier pitch (after glide / pitch env / LFO)
  double modHz     = 41.2;    // final modulator pitch
  double fmIndex   = 0.0;     // 0..15, MOD→CAR
  double fmBoost   = 0.0;     // per-strike velocity term, added to fmIndex
  double xmod      = 0.0;     // 0..1, CAR→MOD
  double timbre    = 0.0;     // 0..5, modulator fold
  double morph     = 0.0;     // 0..3  SIN TRI SAW SQR
  SyncMode sync    = SyncMode::Off;
  bool ring        = false;
  CarrierMode carrier = CarrierMode::Morph;
  double ssDetune  = 0.3;     // SSAW
  double ssMix     = 0.5;
  KsParams ks;                // PLUCK
  double glideSeconds = 0.0;  // RC time constant on PITCH (log domain, 1 V/oct) for both oscillators
};

// Per-sample pitch offsets applied AFTER the glide smoother (pitch envelope,
// LFO vibrato): glide must not smear them. Semitones.
struct OscOffsets {
  double carSemis = 0.0;
  double modSemis = 0.0;
};

class TzfmOscillator {
public:
  void prepare(double oversampledRate, uint32_t seed = 1) {
    ssaw_.prepare(oversampledRate, seed * 7919u + 1u);
    ks_.prepare(oversampledRate, seed * 104729u + 3u);
    sr_    = oversampledRate;
    invSr_ = 1.0 / sr_;
    nyq_   = 0.5 * sr_;
    dcR_   = 1.0 - kTwoPi * 5.0 * invSr_;
    carLog_.prepare(sr_, 0.001);
    modLog_.prepare(sr_, 0.001);
    index_.prepare(sr_, 0.005);
    xmod_.prepare(sr_, 0.005);
    timbre_.prepare(sr_, 0.005);
    morph_.prepare(sr_, 0.005);
    reset();
  }

  void reset() {
    cPhase_ = mPhase_ = 0.0;
    prevCar_ = 0.0;
    dcX_ = dcY_ = 0.0;
    modDelay_.fill(0.0); carDelay_.fill(0.0);
    delayPos_ = 0;
    pendNext_ = 0.0;
    snapOnNext_ = true;
  }

  // Once per block. Values are smoothed from the previous target.
  void setParams(const OscParams& p) {
    sync_ = p.sync;
    ring_ = p.ring;
    carrier_ = p.carrier; ssDetune_ = p.ssDetune; ssMix_ = p.ssMix; ks_p_ = p.ks;
    // GLIDE is the pitch smoother itself: a one-pole on log2(frequency),
    // never shorter than the 1 ms de-zipper. Carrier and modulator share
    // it, so the FM ratio holds during a slide.
    const double tau = std::max(0.001, p.glideSeconds);
    carLog_.prepare(sr_, tau);
    modLog_.prepare(sr_, tau);
    const double cl = std::log2(std::max(p.carrierHz, 1e-3));
    const double ml = std::log2(std::max(p.modHz, 1e-3));
    const double idx = clamp(p.fmIndex + p.fmBoost, 0.0, 30.0);
    if (snapOnNext_) {
      carLog_.snap(cl); modLog_.snap(ml); index_.snap(idx);
      xmod_.snap(p.xmod); timbre_.snap(p.timbre); morph_.snap(p.morph);
      snapOnNext_ = false;
    } else {
      carLog_.setTarget(cl); modLog_.setTarget(ml); index_.setTarget(idx);
      xmod_.setTarget(p.xmod); timbre_.setTarget(p.timbre); morph_.setTarget(p.morph);
    }
  }

  // Phase reset (RETRIG). Produces a step; callers fade around it if needed.
  // Supersaw phases stay free-running (as the JP-8000).
  void retrigger() { cPhase_ = mPhase_ = 0.0; prevCar_ = 0.0; }

  // PLUCK: strike the string at the current carrier pitch (plus LFO offset on position).
  void pluck(double freqHz, double posLfo = 0.0) { ks_.trigger(freqHz, ks_p_, ks_p_.pos + posLfo); }
  bool stringActive() const { return ks_.active(); }
  SuperSaw& superSaw() { return ssaw_; }
  // Per-sample LFO offsets on the string (stretch) — set by the voice.
  void setKsStretchOffset(double v) { ksStretchOff_ = v; }
  // DUST turned on while silent: start the string quietly
  void startDust(double freqHz) { if (!ks_.active()) ks_.startForDust(freqHz, ks_p_); }

  // Per host sample (or more often); not smoothed.
  void setOffsets(const OscOffsets& o) { carOff_ = o.carSemis / 12.0; modOff_ = o.modSemis / 12.0; }

  // One oversampled sample. Returns the carrier (after DC block and RING);
  // the modulator (after TIMBRE) is written to *modOut if non-null.
  // Both outputs are delayed by 2 oversampled samples (sync BLEP lookahead).
  inline float process(float* modOut = nullptr) {
    const double cHz    = std::exp2(carLog_.next() + carOff_);
    const double mHz    = std::exp2(modLog_.next() + modOff_);
    const double index  = index_.next();
    const double xmod   = xmod_.next();
    const double timbre = timbre_.next();
    const double morph  = morph_.next();

    // ── Modulator ──────────────────────────────────────────────────────
    const double pc    = clamp(prevCar_, -1.0, 1.0);
    const double mInst = mHz + xmod * mHz * pc;            // CAR→MOD
    const double mInc  = mInst * invSr_;
    mPhase_ += mInc;
    wrap(mPhase_);
    double mSample = evalMod(mPhase_, timbre);
    const double mForFm = mSample;                           // FM uses the un-delayed value

    // ── Carrier ────────────────────────────────────────────────────────
    const double fmHz   = index * mHz * mForFm;

    if (carrier_ == CarrierMode::Pluck) {
      // The string follows the carrier pitch like Rings' FREQUENCY input:
      // glide, pitch envelope, LFO pitch and FM all bend it. A delay line
      // cannot run backwards, so FM stops at 20 Hz instead of going through zero.
      const double ksOut = ks_.process(cHz + fmHz, clamp(ks_p_.stretch + ksStretchOff_, 0.0, 1.0), ks_p_.dust);
      prevCar_ = ksOut;
      const double dcOut = ksOut - dcX_ + dcR_ * dcY_;
      dcX_ = ksOut; dcY_ = dcOut;
      mSample += pendNext_; pendNext_ = 0.0;
      modDelay_[delayPos_] = mSample; carDelay_[delayPos_] = dcOut;
      const int oi = (delayPos_ + 2) & 3;
      const double mDel = modDelay_[oi], cDel = carDelay_[oi];
      modDelay_[oi] = 0.0; delayPos_ = (delayPos_ + 1) & 3;
      if (modOut) *modOut = static_cast<float>(mDel);
      return static_cast<float>(ring_ ? cDel * mDel : cDel);
    }

    const double cInst  = clamp(cHz + fmHz, -nyq_, nyq_);
    const double cInc   = cInst * invSr_;
    const double prevPhase = cPhase_;
    cPhase_ += cInc;

    // Sync fires on a forward wrap only (CEM3340 behaviour; backward
    // TZFM wraps have no analogue equivalent).
    if (sync_ != SyncMode::Off && cPhase_ >= 1.0 && prevPhase < 1.0) {
      // Fraction of this sample that has elapsed since the wrap.
      const double since = (cInc > 0.0) ? clamp((cPhase_ - 1.0) / cInc, 0.0, 1.0) : 0.0;
      // Modulator phase at the wrap instant, before and after the event.
      const double oldAtWrap = wrapped(mPhase_ - since * mInc);
      const double newAtWrap = (sync_ == SyncMode::Hard) ? 0.0 : wrapped(1.0 - oldAtWrap);
      const double vOld = evalMod(oldAtWrap, timbre), vNew = evalMod(newAtWrap, timbre);
      // Both modes keep running forward from the new phase (SOFT = phase
      // mirror φ → 1−φ: on a sine, an instant polarity flip of the value
      // with the slope unchanged).
      const double sOld = slopeMod(oldAtWrap, mInc, timbre);
      const double sNew = slopeMod(newAtWrap, mInc, timbre);
      const double dV = vNew - vOld, dS = sNew - sOld;
      // Current sample re-evaluated from the new phase...
      mPhase_ = wrapped(newAtWrap + since * mInc);
      mSample = evalMod(mPhase_, timbre);
      // The carrier advanced this whole sample on the OLD modulator, but
      // for the last `since` of it the modulator had already restarted.
      // Put that part of the FM integral right (trapezoid over the
      // fraction), otherwise the sync period jitters with the sub-sample
      // alignment of the wrap and the spectrum grows a skirt of slow
      // sidebands around every line.
      {
        const double oldAvg = 0.5 * (vOld + mForFm);
        const double newAvg = 0.5 * (vNew + mSample);
        cPhase_ += since * index * mHz * (newAvg - oldAvg) * invSr_;
        if (cPhase_ < 1.0) cPhase_ = 1.0;   // never un-wrap (would double-fire the sync)
      }
      // ...and the band-limiting residuals spread over the two samples
      // already in the delay, this one, and the next.
      modDelay_[(delayPos_ + 2) & 3] += dV * blep4(since - 2.0) + dS * blamp4(since - 2.0); // n-2
      modDelay_[(delayPos_ + 3) & 3] += dV * blep4(since - 1.0) + dS * blamp4(since - 1.0); // n-1
      mSample   += dV * blep4(since)       + dS * blamp4(since);                             // n
      pendNext_ += dV * blep4(since + 1.0) + dS * blamp4(since + 1.0);                       // n+1
    }
    wrap(cPhase_);

    mSample  += pendNext_;
    pendNext_ = 0.0;

    const double dt   = std::max(std::fabs(cInc), 1e-9);
    const double cRaw = (carrier_ == CarrierMode::SuperSaw)
                        ? ssaw_.process(LE_SSAW_FREQ(cInst), ssDetune_, ssMix_)
                        : carrierSample(cPhase_, dt, morph);
    prevCar_ = cRaw;

    // 5 Hz DC blocker (one-pole high-pass).
    const double dcOut = cRaw - dcX_ + dcR_ * dcY_;
    dcX_ = cRaw; dcY_ = dcOut;

    // 2-sample delay so sync residuals can touch earlier samples.
    modDelay_[delayPos_] = mSample;
    carDelay_[delayPos_] = dcOut;
    const int outIdx = (delayPos_ + 2) & 3;
    const double mDel = modDelay_[outIdx];
    const double cDel = carDelay_[outIdx];
    modDelay_[outIdx] = 0.0;                      // slot is free; residuals add into it later
    delayPos_ = (delayPos_ + 1) & 3;

    if (modOut) *modOut = static_cast<float>(mDel);
    return static_cast<float>(ring_ ? cDel * mDel : cDel);
  }

  double carrierPhase() const { return cPhase_; }
  double modPhase()     const { return mPhase_; }

private:
  static inline void wrap(double& p) {
    if (p >= 1.0 || p < 0.0) { p -= std::floor(p); }
  }
  static inline double wrapped(double p) { return p - std::floor(p); }

  static inline double evalMod(double phase, double timbre) {
    return timbreFold(std::sin(kTwoPi * phase), timbre);
  }
  // Slope per sample of the (folded) modulator at `phase` moving by `inc`.
  static inline double slopeMod(double phase, double inc, double timbre) {
    const double h = 1e-3;
    return (evalMod(wrapped(phase + h), timbre) - evalMod(wrapped(phase - h), timbre)) / (2.0 * h) * inc;
  }

  // Rate
  double sr_ = 176400.0, invSr_ = 1.0 / 176400.0, nyq_ = 88200.0, dcR_ = 0.999;
  // Smoothed parameters
  Smoother carLog_, modLog_, index_, xmod_, timbre_, morph_;
  bool snapOnNext_ = true;
  double carOff_ = 0.0, modOff_ = 0.0;   // octaves
  SyncMode sync_ = SyncMode::Off;
  CarrierMode carrier_ = CarrierMode::Morph;
  double ssDetune_ = 0.3, ssMix_ = 0.5, ksStretchOff_ = 0.0;
  KsParams ks_p_;
  SuperSaw ssaw_;
  KsString ks_;
  bool ring_ = false;
  // State (double: accumulates)
  double cPhase_ = 0.0, mPhase_ = 0.0, prevCar_ = 0.0;
  double dcX_ = 0.0, dcY_ = 0.0;
  std::array<double, 4> modDelay_{}, carDelay_{};
  int delayPos_ = 0;
  double pendNext_ = 0.0;
};

} // namespace le
