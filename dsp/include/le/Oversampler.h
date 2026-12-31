#pragma once
// Decimator for a signal generated at 1x, 2x, 4x, 8x or 16x the host rate.
//
// The synth never upsamples anything: the voice runs at the oversampled
// rate and only the result is brought down. So this is just half-band
// stages in series: the two original ones for 4x, and one more light stage
// in front for each further doubling (8x, 16x). Those front stages only have
// to reject bands far above the audio, so the short filter is enough.
// Factor 1 is a pass-through for A/B tests.

#include "Halfband.h"

namespace le {

class Decimator {
public:
  static constexpr int kStageATaps = 27;
  static constexpr int kStageBTaps = 279;

  static constexpr int kMaxFactor = 16;
  static int validFactor(int f) { return f >= 16 ? 16 : f >= 8 ? 8 : f >= 4 ? 4 : f >= 2 ? 2 : 1; }

  void prepare(int factor) {
    factor_ = validFactor(factor);
    pre16_.prepare(7.0); pre8_.prepare(7.0);
    stageA_.prepare(7.0);   // ~70 dB is plenty: only 0.5fs..1.5fs matters here
    stageB_.prepare(10.3);  // ~100 dB from 0.263 fs_in
    reset();
  }

  void reset() { pre16_.reset(); pre8_.reset(); stageA_.reset(); stageB_.reset(); }
  int factor() const { return factor_; }

  // `in` holds factor() samples; returns one output sample.
  inline float process(const float* in) {
    float four[4];
    switch (factor_) {
      case 16: {
        float eight[8];
        for (int i = 0; i < 8; ++i) eight[i] = pre16_.process(in[2 * i], in[2 * i + 1]);
        for (int i = 0; i < 4; ++i) four[i] = pre8_.process(eight[2 * i], eight[2 * i + 1]);
        in = four;
        [[fallthrough]];
      }
      case 8:
        if (factor_ == 8) { for (int i = 0; i < 4; ++i) four[i] = pre8_.process(in[2 * i], in[2 * i + 1]); in = four; }
        [[fallthrough]];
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
    const double b = Halfband2x<kStageBTaps>::delayInputSamples() / 2.0, a = Halfband2x<kStageATaps>::delayInputSamples();
    switch (factor_) {
      case 16: return b + a / 4.0 + a / 8.0 + a / 16.0;
      case 8:  return b + a / 4.0 + a / 8.0;
      case 4: return Halfband2x<kStageBTaps>::delayInputSamples() / 2.0
                   + Halfband2x<kStageATaps>::delayInputSamples() / 4.0;
      case 2: return Halfband2x<kStageBTaps>::delayInputSamples() / 2.0;
      default: return 0.0;
    }
  }

private:
  int factor_ = 4;
  Halfband2x<kStageATaps> pre16_, pre8_, stageA_;
  Halfband2x<kStageBTaps> stageB_;
};

} // namespace le
