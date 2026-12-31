#pragma once
// The two LFOs, as in the Electron's oscillator worklet (audio-rate there,
// host-rate here — every host sample, which is what the smoothed targets
// downstream need). Shapes: sine, triangle, square, saw up/down, Voss–
// McCartney pink (per cycle), stepped random, Wogglebug (stepped random
// through an under-damped SVF at 1.2× the rate, Q 1.5). Both LFOs sum on
// each target. LFO 2 runs at phaseOffset. Cross-rate modulation uses the
// other LFO's previous value (unipolar) × 4 × depth.

#include <cmath>
#include <array>
#include "Common.h"
#include "Rng.h"

namespace le {

enum class LfoShape : int { Sine = 0, Triangle, Square, SawUp, SawDown, Pink, RandStep, Woggle };

struct LfoSettings {
  LfoShape shape = LfoShape::Sine;
  bool unipolar = false;
  double rateHz = 1.0;
  // Depths, in the Electron's knob units
  double depthFm = 0, depthFold = 0, depthFoldFb = 0, depthMorph = 0, depthTimbre = 0, depthCutoff = 0;
  double depthPitch = 0, depthModPitch = 0, depthXmod = 0, depthLfoRate = 0, depthStrikeDec = 0;
  double depthKsStretch = 0, depthKsPos = 0, depthPitchEnv = 0;
};

// What the LFOs add to the knobs this sample (the worklet's s* sums).
struct LfoOffsets {
  double fm = 0, fold = 0, foldFb = 0, morph = 0, timbre = 0, cutoffSemis = 0;
  double pitchSemis = 0, modOct = 0, xmod = 0, ksStretch = 0, ksPos = 0;
  // sampled at strike time by the voice:
  double strikeDecMs = 0, pitchEnvSemis = 0;
};

class LfoPair {
public:
  void prepare(double rate, uint32_t seed = 1234) {
    sr_ = rate; rng_.reseed(seed);
    for (auto& r : rnd_) { r = RandState{}; r.target = rng_.bipolar(); for (auto& p : r.pinkRegs) p = rng_.bipolar(); }
    reset();
  }
  void reset() { ph_ = {0.0, 0.0}; v_ = {0.0, 0.0}; }
  void resetPhase() { ph_ = {0.0, 0.0}; }
  void setSettings(const LfoSettings& a, const LfoSettings& b, double phaseOffset01) { s_[0] = a; s_[1] = b; phOff_ = phaseOffset01; }
  // Euclidean S&H: snap the random shapes to a new value on a pulse
  void sampleAndHold(bool lfo1, bool lfo2) {
    if (lfo1) { rnd_[0].val = rnd_[0].target; rnd_[0].target = rng_.bipolar(); }
    if (lfo2) { rnd_[1].val = rnd_[1].target; rnd_[1].target = rng_.bipolar(); }
  }
  const std::array<double, 2>& values() const { return v_; }
  const std::array<double, 2>& phases() const { return ph_; }

  inline LfoOffsets next() {
    const double inv = 1.0 / sr_;
    const double r0 = s_[0].rateHz * (1.0 + ((v_[1] + 1.0) * 0.5) * (s_[1].depthLfoRate / 100.0) * 4.0);
    const double r1 = s_[1].rateHz * (1.0 + ((v_[0] + 1.0) * 0.5) * (s_[0].depthLfoRate / 100.0) * 4.0);
    ph_[0] += r0 * inv; if (ph_[0] >= 1.0) ph_[0] -= 1.0;
    ph_[1] += r1 * inv; if (ph_[1] >= 1.0) ph_[1] -= 1.0;
    const double v0 = value(0, ph_[0], r0 * inv);
    double p1 = ph_[1] + phOff_; if (p1 >= 1.0) p1 -= 1.0;
    const double v1 = value(1, p1, r1 * inv);
    v_[0] = v0; v_[1] = v1;

    LfoOffsets o;
    for (int j = 0; j < 2; ++j) {
      const LfoSettings& s = s_[j];
      const double raw = j ? v1 : v0;
      const double v = s.unipolar ? (raw + 1.0) * 0.5 : raw;
      o.fm          += v * s.depthFm / 100.0 * 15.0;
      o.fold        += v * s.depthFold / 100.0 * 5.0;
      o.morph       += v * s.depthMorph / 100.0 * 1.5;
      o.foldFb      += v * s.depthFoldFb / 100.0 * 30.0;      // in knob %
      o.cutoffSemis += v * s.depthCutoff / 100.0 * 48.0;
      o.timbre      += v * s.depthTimbre / 100.0 * 5.0;
      o.xmod        += v * s.depthXmod / 100.0;
      o.ksStretch   += v * s.depthKsStretch / 100.0 * 0.9;
      o.ksPos       += v * s.depthKsPos / 100.0 * 0.5;
      o.pitchSemis  += raw * s.depthPitch;                    // always bipolar
      o.modOct      += raw * (s.depthModPitch / 12.0 * 2.0);  // always bipolar, octaves
      o.strikeDecMs += v * s.depthStrikeDec * 9.5;
      o.pitchEnvSemis += v * s.depthPitchEnv * 0.24;
    }
    return o;
  }

private:
  struct RandState {
    double val = 0, target = 0, prevPhase = 0;
    std::array<double, 8> pinkRegs{}; int pinkCtr = 0; double pinkPrev = 0, pinkTarget = 0;
    bool wInit = false; double wLp = 0, wBp = 0;
  };

  inline double value(int i, double phase, double dPhase) {
    RandState& r = rnd_[static_cast<size_t>(i)];
    switch (s_[i].shape) {
      case LfoShape::Sine:     return std::sin(kTwoPi * phase);
      case LfoShape::Triangle: return 1.0 - 4.0 * std::fabs(phase - 0.5);
      case LfoShape::Square:   return phase < 0.5 ? 1.0 : -1.0;
      case LfoShape::SawUp:    return 2.0 * phase - 1.0;
      case LfoShape::SawDown:  return 1.0 - 2.0 * phase;
      case LfoShape::Pink: {
        if (phase < r.prevPhase) {
          r.pinkCtr = (r.pinkCtr + 1) & 0xff;
          if (r.pinkCtr != 0) { int k = 0; while (!((r.pinkCtr >> k) & 1)) ++k; r.pinkRegs[static_cast<size_t>(k)] = rng_.bipolar(); }
          r.pinkPrev = r.pinkTarget;
          double sum = rng_.bipolar(); for (double p : r.pinkRegs) sum += p;
          r.pinkTarget = clamp(sum / 9.0 * 2.33, -1.0, 1.0);
        }
        r.prevPhase = phase;
        return r.pinkPrev + (r.pinkTarget - r.pinkPrev) * phase;
      }
      case LfoShape::RandStep:
        if (phase < r.prevPhase) { r.val = r.target; r.target = rng_.bipolar(); }
        r.prevPhase = phase;
        return r.val;
      case LfoShape::Woggle: {
        if (phase < r.prevPhase) { r.val = r.target; r.target = rng_.bipolar() * 0.75; }
        r.prevPhase = phase;
        if (!r.wInit) { r.wLp = r.val; r.wBp = 0.0; r.wInit = true; }
        const double fc = clamp(dPhase * sr_ * 1.2, 0.005, sr_ / 8.0);
        const double g = std::tan(kPi * fc / sr_), rq = 1.0 / 1.5, h = 1.0 / (1.0 + rq * g + g * g);
        const double hp = (r.val - rq * r.wBp - g * r.wBp - r.wLp) * h;
        const double bp = g * hp + r.wBp; r.wBp = g * hp + bp;
        const double lp = g * bp + r.wLp; r.wLp = g * bp + lp;
        return clamp(lp, -1.0, 1.0);
      }
    }
    return 0.0;
  }

  double sr_ = 44100.0, phOff_ = 0.0;
  std::array<LfoSettings, 2> s_{};
  std::array<double, 2> ph_{}, v_{};
  std::array<RandState, 2> rnd_{};
  Rng rng_;
};

} // namespace le
