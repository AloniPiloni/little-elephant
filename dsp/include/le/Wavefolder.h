#pragma once
// PRE → fold drive → triangle wavefolder with feedback → 5 Hz DC blocker.
// Ported from the Electron Elephant's Web Audio chain (preIn ×¼ → PRE
// WaveShaper → foldDriveNode → waveFolder WaveShaper → DelayNode feedback →
// IIR DC blocker), evaluated as exact functions instead of 8192-point
// curves, at the voice's oversampled rate.
//
//   PRE (x):  biased tanh, y = (tanh(k(x+b)) − mid)/half, k = 1+2·pre, b = 0.4·pre,
//             mid/half chosen so ±1 maps to ±1; identity at pre < 0.001.
//   drive:    u = PRE(x)·gain + fb·delayed,  gain = (FOLD+1)/8  (FOLD 0..5)
//             u is clamped to ±1 (the WaveShaper's input domain).
//   fold:     y = softclip(reflect(8u + SYMM), 0.96)   SYMM −1..+1 fold units
//   feedback: y delayed by FB DELAY ms (the Electron's DelayNode(0) was one
//             render quantum, 128 samples = 2.9 ms at 44.1 kHz — the default).
//   DC:       one-pole high-pass at 5 Hz.

#include <array>
#include <cmath>
#include "Common.h"
#include "Timbre.h"

namespace le {

inline double preShape(double x, double pre) {
  const double p = clamp(pre, 0.0, 1.0);
  if (p < 0.001) return x;
  const double k = 1.0 + 2.0 * p, b = 0.4 * p;
  const double hi = std::tanh(k * (1.0 + b)), lo = std::tanh(k * (b - 1.0));
  const double mid = 0.5 * (hi + lo), half = 0.5 * (hi - lo);
  return (std::tanh(k * (x + b)) - mid) / half;
}

inline double foldShape(double u, double symm) {
  return softClip(foldTriangle(8.0 * clamp(u, -1.0, 1.0) + symm), 0.96);
}

class Wavefolder {
public:
  static constexpr double kMaxDelayMs = 10.0;

  void prepare(double rate) {
    rate_ = rate;
    dcR_  = 1.0 - kTwoPi * 5.0 * (1.0 / rate);
    reset();
  }
  void reset() { buf_.fill(0.0); wr_ = 0; dcX_ = dcY_ = 0.0; }

  struct Params {
    double pre = 0.0;        // 0..1
    double fold = 0.0;       // 0..5  (knob)
    double symm = 0.0;       // −1..1
    double feedback = 0.0;   // 0..0.3 (knob % / 100)
    double delayMs = 2.9;    // feedback delay
  };

  // Per-sample. foldAdd / fbAdd are the LFO offsets the Electron adds on the
  // drive and feedback gains (already in gain units).
  inline double process(double x, const Params& p, double foldAdd = 0.0, double fbAdd = 0.0) {
    const double pre  = preShape(x, p.pre);
    const double gain = (p.fold + 1.0) / 8.0 + foldAdd;
    const double fb   = p.feedback + fbAdd;
    const double u    = pre * gain + fb * readDelayed(p.delayMs);
    const double y    = foldShape(u, p.symm);
    buf_[wr_] = y; wr_ = (wr_ + 1) & kMask;
    const double out = y - dcX_ + dcR_ * dcY_;
    dcX_ = y; dcY_ = out;
    return out;
  }

private:
  static constexpr int kBufSize = 16384;   // 10 ms at 4×192 kHz = 7680
  static constexpr int kMask = kBufSize - 1;

  inline double readDelayed(double ms) const {
    const double d = clamp(ms, 0.0, kMaxDelayMs) * 0.001 * rate_;
    const double dmin = 1.0;                 // at least one sample: it is a feedback loop
    const double dd = std::max(d, dmin);
    const int    di = static_cast<int>(dd);
    const double fr = dd - di;
    const double a = buf_[(wr_ - di) & kMask];
    const double b = buf_[(wr_ - di - 1) & kMask];
    return a + fr * (b - a);
  }

  double rate_ = 176400.0, dcR_ = 0.999, dcX_ = 0.0, dcY_ = 0.0;
  std::array<double, kBufSize> buf_{};
  int wr_ = 0;
};

} // namespace le
