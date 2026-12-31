#pragma once
// Runs the TZFM oscillator at 1x / 2x / 4x the host rate and decimates.
// Later the whole voice (fold, PRE, Ripples) slots in here between the
// oscillator and the decimator, so that everything nonlinear is
// oversampled once and brought down through a single filter.

#include "TzfmOscillator.h"
#include "Oversampler.h"

namespace le {

class TzfmEngine {
public:
  void prepare(double hostRate, int oversampling, uint32_t seed = 1) {
    hostRate_ = hostRate;
    os_ = Decimator::validFactor(oversampling);
    osc_.prepare(hostRate * os_, seed);
    decCar_.prepare(os_);
    decMod_.prepare(os_);
  }
  void reset() { osc_.reset(); decCar_.reset(); decMod_.reset(); }

  void setParams(const OscParams& p) { osc_.setParams(p); }
  void retrigger() { osc_.retrigger(); }

  // Host-rate block. modOut may be null.
  void process(float* out, float* modOut, int n) {
    float c[Decimator::kMaxFactor], m[Decimator::kMaxFactor];
    for (int i = 0; i < n; ++i) {
      for (int k = 0; k < os_; ++k) c[k] = osc_.process(&m[k]);
      out[i] = decCar_.process(c);
      if (modOut) modOut[i] = decMod_.process(m);
      else        (void) decMod_.process(m);
    }
  }

  int oversampling() const { return os_; }
  double latencySamples() const { return decCar_.latencySamples() + 2.0 / os_; }
  TzfmOscillator& oscillator() { return osc_; }

private:
  double hostRate_ = 44100.0;
  int os_ = 4;
  TzfmOscillator osc_;
  Decimator decCar_, decMod_;
};

} // namespace le
