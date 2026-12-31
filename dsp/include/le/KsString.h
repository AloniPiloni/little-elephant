#pragma once
// Plucked string — Karplus–Strong family, structured like the Mutable
// Instruments Rings string (delay line + long dispersion allpass + loop
// lowpass + RT60 loop gain + in-loop DC blocker), ported from the Electron
// Elephant including its tuning compensation (the phase delay of the
// lowpass, the allpass and the DC blocker is taken off the main delay, so
// the note stays in tune as STRETCH rises — Rings itself drifts sharp).
//
// Differences from the Electron: the main delay is read with 4-point
// Hermite interpolation instead of linear (linear adds a fraction-dependent
// lowpass and detunes upper partials), buffers are sized for the oversampled
// rate, nothing allocates at trigger time, and the one-pole coefficients
// (BRIGHT's loop lowpass, the soft-noise burst) are defined at the
// Electron's 44.1 kHz and mapped to the running rate, so BRIGHT means the
// same cutoff in hertz whatever the oversampling.
//
// Runs at the oscillator's (oversampled) rate.

#include <array>
#include <cmath>
#include "Common.h"
#include "Rng.h"

namespace le {

struct KsParams {
  double bright = 0.5;    // 0..1  loop lowpass coefficient (clamped 0.05..0.999)
  double damp = 0.75;     // 0..1  DECAY (Rings DAMPING curve)
  double excite = 0.5;    // 0..1  0 sine, 0.25 soft noise, 0.5 white, 0.75 dust starter
  double stretch = 0.0;   // 0..1  dispersion
  double pos = 0.25;      // 0..0.5 pick position
  double dust = 0.0;      // 0..1  continuous excitation density
};

class KsString {
public:
  static constexpr int kBufSize = 65536;   // 768 kHz / 65536 = 11.7 Hz lowest at 4×192 kHz
  static constexpr int kMask = kBufSize - 1;

  void prepare(double rate, uint32_t seed = 4242) {
    sr_ = rate; rng_.reseed(seed);
    dcR_ = 1.0 - 3.0 / rate;
    reset();
  }
  void reset() {
    buf_.fill(0.0); ap_.fill(0.0); wr_ = 0; apW_ = 0; loopSt_ = 0.0; dcX_ = dcY_ = 0.0;
    active_ = false; quiet_ = 0; tF_ = -1.0; exLp_ = exBp_ = 0.0;
  }
  bool active() const { return active_; }

  // Pluck at `freq` with the current params (the LFO offset on pos is added by the caller).
  static constexpr double kRefRate = 44100.0;
  // One-pole pole (1 − b) defined at 44.1 kHz → coefficient at this rate.
  inline double mapCoeff(double b) const { return 1.0 - std::pow(1.0 - b, kRefRate / sr_); }

  void trigger(double freq, const KsParams& p, double posWithLfo) {
    p_ = p;
    bright_ = mapCoeff(clamp(p.bright, 0.05, 0.999));
    pos_ = clamp(posWithLfo, 0.0, 0.5);
    tF_ = -1.0;
    retune(freq, p.stretch);
    ap_.fill(0.0); apW_ = 0;
    loopSt_ = 0.0; dcX_ = dcY_ = 0.0;
    wr_ = n_ + 1;
    quiet_ = 0;
    const double excite = clamp(p.excite, 0.0, 1.0);

    const int excLen = n_ + 2;
    buf_.fill(0.0);
    // Excitation: one period. SINE goes in raw; the noise bursts go through
    // the exciter lowpass (Q 0.5) three times around the loop, as the
    // Electron does, so the filter's tail is kept. ap_ is scratch here.
    if (excite < 0.25) {
      for (int i = 0; i < excLen; ++i) buf_[static_cast<size_t>(i)] = 0.9 * std::sin(kTwoPi * i / excLen);
    } else {
      double s2 = 0.0, lp = 0.0, bp = 0.0;
      const double g = exG_, r = 2.0, h = 1.0 / (1.0 + r * g + g * g);
      const double sn = mapCoeff(0.5);   // the soft-noise one-pole, 0.5 at 44.1 kHz
      // Noise power per hertz must not depend on the running rate: white noise
      // of unit variance per sample has 1/rate of PSD, so scale by √(rate/44.1k);
      // the one-pole's output variance is c/(2−c), so match it to 0.5's.
      const double whiteGain = std::sqrt(sr_ / kRefRate);
      const double softGain  = whiteGain * std::sqrt((0.5 / 1.5) / (sn / (2.0 - sn)));
      for (int i = 0; i < excLen; ++i) {
        double v;
        if (excite < 0.5)      { s2 = sn * rng_.bipolar() + (1.0 - sn) * s2; v = s2 * softGain; }
        else if (excite < 0.75) v = rng_.bipolar() * whiteGain;
        else                   { s2 = sn * rng_.bipolar() + (1.0 - sn) * s2; v = s2 * 0.1 * softGain; }
        ap_[static_cast<size_t>(i)] = v;
      }
      for (int i = 0; i < excLen * 3; ++i) {
        const double x = i < excLen ? ap_[static_cast<size_t>(i)] : 0.0;
        const double hp = (x - r * bp - g * bp - lp) * h;
        const double b2 = g * hp + bp; bp = g * hp + b2;
        const double l2 = g * b2 + lp; lp = g * b2 + l2;
        buf_[static_cast<size_t>(i % excLen)] += 1.6 * l2;
      }
      ap_.fill(0.0);
    }
    // Pick position comb (Jaffe & Smith), wrapped around the period
    const int posDelay = static_cast<int>(std::lround(pos_ * sr_ / std::max(20.0, freq)));
    if (posDelay > 1 && posDelay < excLen) {
      for (int i = 0; i < excLen; ++i) ap_[static_cast<size_t>(i)] = buf_[static_cast<size_t>(i)];
      for (int i = 0; i < excLen; ++i)
        buf_[static_cast<size_t>(i)] = ap_[static_cast<size_t>(i)] - ap_[static_cast<size_t>((i - posDelay + excLen) % excLen)];
      ap_.fill(0.0);
    }
    active_ = true;
  }

  // Start the string quietly for DUST when it is silent.
  void startForDust(double freq, const KsParams& p) {
    KsParams q = p; q.excite = 0.45;
    trigger(freq, q, p.pos);
  }

  // One sample; freq follows glide / pitch env / LFO / FM. stretch may carry an LFO offset.
  inline double process(double freq, double stretch, double dust) {
    if (!active_) return 0.0;
    retune(freq, stretch);
    const int N = n_;
    // Main delay, 4-point Hermite around N + frac samples back
    const double ym1 = buf_[static_cast<size_t>((wr_ - N + 1) & kMask)];
    const double y0  = buf_[static_cast<size_t>((wr_ - N) & kMask)];
    const double y1  = buf_[static_cast<size_t>((wr_ - N - 1) & kMask)];
    const double y2  = buf_[static_cast<size_t>((wr_ - N - 2) & kMask)];
    double s = hermite(frac_, ym1, y0, y1, y2);

    if (apD_ > 0.0) {
      const int Di = static_cast<int>(apD_); const double Df = apD_ - Di;
      const double r0 = ap_[static_cast<size_t>((apW_ - Di) & kMask)], r1 = ap_[static_cast<size_t>((apW_ - Di - 1) & kMask)];
      const double read = r0 + Df * (r1 - r0);
      const double v = s + apG_ * read;
      ap_[static_cast<size_t>(apW_)] = v; apW_ = (apW_ + 1) & kMask;
      s = -apG_ * v + read;
    }
    const double loopOut = bright_ * s + (1.0 - bright_) * loopSt_;
    loopSt_ = loopOut;
    double out = gain_ * loopOut;

    if (dust > 0.0) {
      // df is the chance of an impulse per sample AT 44.1 kHz (the Electron's rate).
      // Keep the same impulses per second at any rate, and give each one the same
      // area (amplitude × sample time), so DUST sounds the same at 1×, 4× or 16×.
      // (It used to fire per sample at any rate: 12 dB quieter at 4× than at 1×.)
      const double df = 0.00005 + 0.99995 * dust * dust;
      const double pr = 1.0 - std::pow(1.0 - df, kRefRate / sr_);
      const double u = rng_.uniform();
      const double imp = u < pr ? (u / pr) * (8.0 - 6.0 * df) * 0.08 * (sr_ / kRefRate) : 0.0;
      // exciter SVF, Q 1
      const double g = exG_, r = 1.0, h = 1.0 / (1.0 + r * g + g * g);
      const double hp = (imp - r * exBp_ - g * exBp_ - exLp_) * h;
      const double bp = g * hp + exBp_; exBp_ = g * hp + bp;
      const double lp = g * bp + exLp_; exLp_ = g * bp + lp;
      out += lp;
      active_ = true;
    }
    out = clamp(out, -4.0, 4.0);
    const double dcY = out - dcX_ + dcR_ * dcY_;
    dcX_ = out; dcY_ = dcY; out = dcY;

    buf_[static_cast<size_t>(wr_)] = out; wr_ = (wr_ + 1) & kMask;
    quiet_ = std::fabs(out) < 1e-6 ? quiet_ + 1 : 0;
    if (dust <= 0.0 && quiet_ > static_cast<int>(sr_ * 0.1)) active_ = false;
    return out;
  }

private:
  static inline double hermite(double t, double ym1, double y0, double y1, double y2) {
    const double c0 = y0, c1 = 0.5 * (y1 - ym1), c2 = ym1 - 2.5 * y0 + 2.0 * y1 - 0.5 * y2, c3 = 0.5 * (y2 - ym1) + 1.5 * (y0 - y1);
    return ((c3 * t + c2) * t + c1) * t + c0;
  }

  void retune(double freq, double stretch) {
    const double f = clamp(freq, 20.0, sr_ * 0.45);
    const double b = bright_, d = clamp(stretch, 0.0, 1.0), dm = clamp(p_.damp, 0.0, 1.0);
    const double bk = clamp(p_.bright, 0.05, 0.999);   // knob value, for the exciter cutoff
    if (f == tF_ && b == tB_ && d == tC_ && dm == tD_) return;
    tF_ = f; tB_ = b; tC_ = d; tD_ = dm;
    const double P = sr_ / f;
    const double w = kTwoPi * f / sr_, sw = std::sin(w), cw = std::cos(w);
    const double lf = dm * (2.0 - dm);
    const double rt60 = 0.07 * std::exp2(lf * 8.0) * sr_;
    double g = std::exp2(std::max(-120.0 * P / rt60, -127.0) / 12.0);
    if (dm >= 0.95) g += 20.0 * (dm - 0.95) * (1.0 - g);
    gain_ = std::min(1.0, g);
    const double a1 = 1.0 - b;
    const double lpDelay = std::atan2(a1 * sw, 1.0 - a1 * cw) / w;
    double apD = 0.0, apG = 0.0, apDelay = 0.0;
    if (d > 0.0) {
      apD = P * d * (2.0 - d) * 0.475;
      apG = -0.618 * d / (0.15 + d);
      const double th = w * apD;
      apDelay = apD - 2.0 * std::atan2(-apG * std::sin(th), 1.0 - apG * std::cos(th)) / w;
    }
    const double R = dcR_;
    const double dcDelay = -(std::atan2(sw, 1.0 - cw) - std::atan2(R * sw, 1.0 - R * cw)) / w;
    double L = P - lpDelay - apDelay - dcDelay;
    if (apD < 4.0 || L < 4.0) { apD = 0.0; apG = 0.0; L = P - lpDelay - dcDelay; }
    apD_ = std::min(apD, static_cast<double>(kBufSize - 3));
    apG_ = apG;
    n_ = clamp(static_cast<int>(std::floor(L)), 3, kBufSize - 4);
    frac_ = clamp(L - n_, 0.0, 1.0);
    // Exciter lowpass (Plaits/DaisySP StringVoice): cutoff = 4f·2^(6(c−0.5)), c = b(2−b)
    const double cb = bk * (2.0 - bk);
    const double fcx = std::min(4.0 * f * std::exp2((cb - 0.5) * 6.0), sr_ * 0.49);
    exG_ = std::tan(kPi * fcx / sr_);
  }

  double sr_ = 176400.0, dcR_ = 0.99998;
  Rng rng_;
  KsParams p_;
  std::array<double, kBufSize> buf_{}, ap_{};
  int wr_ = 0, apW_ = 0, n_ = 100, quiet_ = 0;
  double frac_ = 0.0, apD_ = 0.0, apG_ = 0.0, gain_ = 0.999, bright_ = 0.5, pos_ = 0.25;
  double loopSt_ = 0.0, dcX_ = 0.0, dcY_ = 0.0, exG_ = 0.1, exLp_ = 0.0, exBp_ = 0.0;
  double tF_ = -1.0, tB_ = -1.0, tC_ = -1.0, tD_ = -1.0;
  bool active_ = false;
};

} // namespace le
