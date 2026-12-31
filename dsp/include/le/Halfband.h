#pragma once
// Kaiser-windowed half-band FIR, decimating by 2.
//
// A half-band filter has every other tap zero (except the centre), so an
// N-tap filter costs about N/2 multiplies per output. Two stages make the
// 4x decimator in Oversampler.h:
//
//   stage A  (4fs -> 2fs): 27 taps. Only the band that will alias into
//            0..fs/2 after the NEXT stage matters, so the transition can be
//            wide (fs/2 .. 3fs/2) and the filter short.
//   stage B  (2fs -> fs):  279 taps, >100 dB stopband. Passband to about
//            0.477 fs (21.0 kHz at 44.1 kHz, 22.9 kHz at 48 kHz), stopband
//            from 0.523 fs (23.1 kHz at 44.1 kHz). Content between fs/2 and
//            the stopband edge folds back, attenuated, into the top ~1 kHz
//            below fs/2 — the sacrificial band every oversampled synth has.
//            This filter is the one that defines the sound; ~140 multiplies
//            per host sample.
//
// Coefficients are designed in prepare() from the Kaiser formula so the
// library has no data tables; the design is verified by tests/test_halfband.
//
// No allocation: the delay line is a fixed array.

#include <array>
#include <cmath>
#include "Common.h"

namespace le {

namespace detail {
inline double besselI0(double x) {
  // Series expansion of the zeroth-order modified Bessel function.
  double sum = 1.0, term = 1.0;
  const double hx = x * 0.5;
  for (int k = 1; k < 60; ++k) {
    term *= (hx / k) * (hx / k);
    sum += term;
    if (term < 1e-17 * sum) break;
  }
  return sum;
}
} // namespace detail

template <int N>
class Halfband2x {
  static_assert(N % 2 == 1 && (N - 3) % 4 == 0, "half-band length must be 4M+3");
  static constexpr int kBufSize = 512;                 // >= N, power of two
  static constexpr int kMask    = kBufSize - 1;
  static_assert(kBufSize >= N, "buffer too small for filter length");
  static constexpr int kCentre  = (N - 1) / 2;
  static constexpr int kNonZero = (N + 3) / 2;         // centre + the odd-offset taps

public:
  // beta sets the stopband attenuation (Kaiser): 10.06 ~ 100 dB.
  void prepare(double beta) {
    const double i0b = detail::besselI0(beta);
    double sum = 0.0;
    for (int k = -kCentre; k <= kCentre; ++k) {
      double h;
      if (k == 0)            h = 0.5;
      else if ((k & 1) == 0) h = 0.0;
      else {
        const double x = 0.5 * k;
        h = 0.5 * std::sin(kPi * x) / (kPi * x);
        const double r = static_cast<double>(k) / kCentre;
        h *= detail::besselI0(beta * std::sqrt(std::max(0.0, 1.0 - r * r))) / i0b;
      }
      taps_[k + kCentre] = h;
      sum += h;
    }
    for (double& t : taps_) t /= sum;                  // unity gain at DC
    // Index list of the non-zero taps, so process() skips the zeros.
    int j = 0;
    for (int i = 0; i < N; ++i)
      if (taps_[i] != 0.0) { nzIndex_[j] = i; nzTap_[j] = taps_[i]; ++j; }
    reset();
  }

  void reset() { buf_.fill(0.0f); pos_ = 0; }

  // Two input samples in, one output sample out.
  inline float process(float x0, float x1) {
    push(x0);
    push(x1);
    double acc = 0.0;
    for (int j = 0; j < kNonZero; ++j)
      acc += nzTap_[j] * buf_[(pos_ - 1 - nzIndex_[j]) & kMask];
    return static_cast<float>(acc);
  }

  // Group delay in input samples.
  static constexpr double delayInputSamples() { return kCentre; }
  double tap(int i) const { return taps_[i]; }
  static constexpr int length() { return N; }

private:
  inline void push(float x) { buf_[pos_] = x; pos_ = (pos_ + 1) & kMask; }

  std::array<double, N>        taps_{};
  std::array<int,    kNonZero> nzIndex_{};
  std::array<double, kNonZero> nzTap_{};
  std::array<float,  kBufSize> buf_{};
  int pos_ = 0;
};

} // namespace le
