#pragma once
// Decimator for a signal generated at 1x, 2x or 4x the host rate.
//
// The synth never upsamples anything: the voice runs at the oversampled
// rate and only the result is brought down. So this is just the two
// half-band stages in series. Factor 1 is a pass-through for A/B tests.

#include "Halfband.h"

namespace le {

class Decimator {
public:
  static constexpr int kStageATaps = 27;
  static constexpr int kStageBTaps = 279;

  void prepare(int factor) {
    factor_ = (factor == 4) ? 4 : (factor == 2 ? 2 : 1);
    stageA_.prepare(7.0);   // ~70 dB is plenty: only 0.5fs..1.5fs matters here
    stageB_.prepare(10.3);  // ~100 dB from 0.263 fs_in
    reset();
  }

  void reset() { stageA_.reset(); stageB_.reset(); }
  int factor() const { return factor_; }

  // `in` holds factor() samples; returns one output sample.
  inline float process(const float* in) {
    switch (factor_) {
      case 4: {
        // Explicit sequencing: argument evaluation order is unspecified in
        // C++, and the stage-A history must see the samples in time order.
        const float a0 = stageA_.process(in[0], in[1]);
        const float a1 = stageA_.process(in[2], in[3]);
        return stageB_.process(a0, a1);
      }
      case 2: return stageB_.process(in[0], in[1]);
      default: return in[0];
    }
  }

  // Latency at the host rate, in samples (fractional).
  double latencySamples() const {
    switch (factor_) {
      case 4: return Halfband2x<kStageBTaps>::delayInputSamples() / 2.0
                   + Halfband2x<kStageATaps>::delayInputSamples() / 4.0;
      case 2: return Halfband2x<kStageBTaps>::delayInputSamples() / 2.0;
      default: return 0.0;
    }
  }

private:
  int factor_ = 4;
  Halfband2x<kStageATaps> stageA_;
  Halfband2x<kStageBTaps> stageB_;
};

} // namespace le
