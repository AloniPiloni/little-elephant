#pragma once
// One-pole parameter smoother. Targets arrive once per block from the
// host; every sample on the audio path reads a smoothed value, so a knob
// drag or an automation step never produces a zipper.

#include <cmath>
#include "Common.h"

namespace le {

class Smoother {
public:
  void prepare(double sampleRate, double timeSeconds) {
    coeff_ = onePoleCoeff(timeSeconds, sampleRate);
  }
  void snap(double v)      { target_ = v; value_ = v; }
  void setTarget(double v) { target_ = v; }
  inline double next() {
    value_ += (target_ - value_) * coeff_;
    return value_;
  }
  double value()  const { return value_; }
  double target() const { return target_; }
  bool settled(double eps = 1e-9) const { return std::fabs(target_ - value_) < eps; }

private:
  double value_ = 0.0, target_ = 0.0, coeff_ = 1.0;
};

} // namespace le
