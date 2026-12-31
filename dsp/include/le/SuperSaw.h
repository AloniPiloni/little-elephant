#pragma once
// Roland JP-8000 Super Saw as measured by Adam Szabo, "How to Emulate the
// Super Saw" (2010), ported from the Electron Elephant:
//   · 7 free-running saws, saw j at f·(1 + offset_j·detuneCurve(DETUNE))
//   · detuneCurve: Szabo's 11th-order fit
//   · MIX: centre = −0.55366x + 0.99785, sides = −0.73764x² + 1.2841x + 0.044372
//     (no normalisation: the JP gets louder as MIX rises)
//   · 2-pole high-pass (RBJ, Q 0.707) tracking the fundamental
//   · fixed ×0.27 trim (the Electron's level match)
// Band-limited with the 4-point BLEP here (2-point in the Electron).

#include <array>
#include <cmath>
#include "Common.h"
#include "Shapes.h"
#include "Rng.h"

namespace le {

class SuperSaw {
public:
  void prepare(double rate, uint32_t seed = 77) {
    sr_ = rate; invSr_ = 1.0 / rate;
    Rng rng(seed);
    for (auto& p : ph_) p = rng.uniform();
    hpF_ = -1.0; x1_ = x2_ = y1_ = y2_ = 0.0;
  }
  // Start phases (0..1) of the seven saws. Normally random; tests set them so
  // two engines can be compared on identical input.
  void setPhases(const std::array<double, 7>& ph) { ph_ = ph; }

  // instHz: instantaneous frequency after FM (the caller decides whether it may be negative). Returns the trimmed stack.
  inline double process(double instHz, double detune, double mix) {
    const double x = clamp(detune, 0.0, 1.0);
    const double dc = ((((((((((10028.7312891634 * x - 50818.8652045924) * x + 111363.4808729368) * x
                   - 138150.6761080548) * x + 106649.6679158292) * x - 53046.9642751875) * x
                   + 17019.9518580080) * x - 3425.0836591318) * x + 404.2703938388) * x
                   - 24.1878824391) * x + 0.6717417634) * x + 0.0030115596;
    const double m = clamp(mix, 0.0, 1.0);
    const double cA = -0.55366 * m + 0.99785;
    const double sA = -0.73764 * m * m + 1.2841 * m + 0.044372;
    double sum = 0.0;
    for (int j = 0; j < 7; ++j) {
      const double df = instHz * (1.0 + kOffsets[static_cast<size_t>(j)] * dc) * invSr_;
      double& p = ph_[static_cast<size_t>(j)];
      p += df; if (p >= 1.0 || p < 0.0) p -= std::floor(p);
      sum += sawShape(p, std::max(std::fabs(df), 1e-9)) * (j == 3 ? cA : sA);
    }
    // High-pass tracking the fundamental
    const double fc = clamp(std::fabs(instHz), 20.0, sr_ * 0.45);
    if (std::fabs(fc - hpF_) > hpF_ * 0.01) {
      hpF_ = fc;
      const double w = kTwoPi * fc * invSr_, cs = std::cos(w), al = std::sin(w) / (2.0 * 0.7071), a0 = 1.0 + al;
      b0_ = (1.0 + cs) / 2.0 / a0; b1_ = -(1.0 + cs) / a0; b2_ = b0_; a1_ = -2.0 * cs / a0; a2_ = (1.0 - al) / a0;
    }
    const double y = b0_ * sum + b1_ * x1_ + b2_ * x2_ - a1_ * y1_ - a2_ * y2_;
    x2_ = x1_; x1_ = sum; y2_ = y1_; y1_ = y;
    return y * 0.27;
  }

private:
  static constexpr std::array<double, 7> kOffsets{-0.11002313, -0.06288439, -0.01952356, 0.0, 0.01991221, 0.06216538, 0.10745242};
  double sr_ = 176400.0, invSr_ = 1.0 / 176400.0;
  std::array<double, 7> ph_{};
  double hpF_ = -1.0, b0_ = 1, b1_ = 0, b2_ = 0, a1_ = 0, a2_ = 0, x1_ = 0, x2_ = 0, y1_ = 0, y2_ = 0;
};

} // namespace le
