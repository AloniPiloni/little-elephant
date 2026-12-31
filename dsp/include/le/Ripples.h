#pragma once
// Mutable Instruments Ripples (2020) — circuit model.
//
// Written from the module's published schematic (CC-BY-SA, Émilie Gillet)
// and the component values documented in Tyler Coy's analysis of it. The
// equations are the circuit's; the code is ours.
//
//   Core: four identical VCA-integrator cells (SSI2164 + op-amp integrator).
//         The 2164's input is a virtual ground, so each cell is
//             dv/dt = −ω · (v_in + v)        ω = 2π·fc,  fc ≤ 20 kHz
//         with a 1 % self-modulation term for the cell's even harmonics and
//         the op-amp rails at ±10.6 V. Four inversions: LP4 is in phase.
//   Resonance: the last cell's output, divided 1/23, meets a high-passed copy
//         of the input (1/301, 2.4 Hz) at an LM13700 OTA whose output current
//         i = i_abc · tanh(v/2V_T) feeds the first cell through 33 kΩ.
//         The tanh is the only saturation in the loop: it caps the resonant
//         peak softly (|v4| above ~2.3 V) and lets the passband through
//         clean — this is why Ripples keeps its bass under resonance and
//         self-oscillates as a clean sine. i_abc = 194 µA × knob.
//   Outputs: LP2 = v2 × (−100/39), LP4 = v4 × (−100/33),
//            BP2 = (v1 + v2) × (−100/39)   (v1 is inverted, so this is 2nd−1st)
//         Signs are flipped here so LP4 is non-inverting; audibly irrelevant.
//         The hardware's LP2 jack sits 1.45 dB under LP4 and BP2 peaks about
//         7.5 dB under it; those are output-amplifier constants, not the
//         filter, and in a plugin the three modes should sit at one
//         loudness. They are trimmed here to the levels the Electron's
//         voices were built on: LP2 to unity passband, BP2 ×1.55 (+3.8 dB).
//   Levels: ±1.0 in == ±5 V (Eurorack). Unity passband gain on LP4.
//
// Integration: classic RK4 on the 4-state ODE at the oversampled rate, with
// automatic substeps so ω·dt stays below 0.9 (see process()) even
// when the voice runs at 1× and the cutoff is at 20 kHz.

#include <array>
#include <cmath>
#include "Common.h"

namespace le {

class Ripples {
public:
  enum class Mode : int { LP4 = 0, LP2 = 1, BP2 = 2 };

  void prepare(double rate) {
    rate_ = rate; dt_ = 1.0 / rate;
    // Feedforward high-pass: R = 301 kΩ, C = 220 nF → 2.4 Hz
    const double fc = 1.0 / (kTwoPi * 301e3 * 220e-9);
    ffCoeff_ = onePoleCoeff(1.0 / (kTwoPi * fc), rate);
    reset();
  }
  void reset() { v_.fill(0.0); ffLp_ = 0.0; }

  // cutoffHz: 20..20000 (clamped). resonance: 0..1 knob. in: ±1 nominal.
  inline double process(double in, double cutoffHz, double resonance, Mode mode) {
    const double fc    = clamp(cutoffHz, 20.0, 20000.0);
    const double omega = kTwoPi * fc;
    const double iAbc  = 193.6e-6 * clamp(resonance, 0.0, 1.0);
    const double xin   = in * 5.0;                       // volts

    // Feedforward: high-passed input at the OTA's + terminal (÷301)
    ffLp_ += (xin - ffLp_) * ffCoeff_;
    const double ff = (xin - ffLp_) * (1.0 / 301.0);
    const double driveV = xin * (33.0 / 100.0);           // input resistor network

    // Substeps keep RK4 inside its stability region. With resonance the four
    // cells are coupled, and the fastest mode of the loop sits at about
    // 2.3 ω off the real axis (K^(1/4) = 1.5 at full resonance), so the limit is
    // ω·h <= 0.9, not the 2.78 of a single real pole. At 1.4 the filter rang at
    // the Nyquist rate from RESONANCE 70 % with the cutoff near the top, at 1× and 2×.
    const double wdt = omega * dt_;
    const int steps = wdt > 0.9 ? std::min(4, static_cast<int>(std::ceil(wdt / 0.9))) : 1;
    const double h = dt_ / steps;
    for (int s = 0; s < steps; ++s) rk4(h, omega, iAbc, ff, driveV);

    for (double& v : v_) v = clamp(v, -10.6, 10.6);     // op-amp rails

    double out;
    switch (mode) {
      case Mode::LP2: out = v_[1] * (100.0 / 33.0); break;                  // trimmed to unity (hardware: 100/39)
      case Mode::BP2: out = (v_[0] + v_[1]) * (100.0 / 39.0) * 1.55; break; // trimmed +3.8 dB (see header)
      default:        out = v_[3] * (100.0 / 33.0); break;
    }
    return out * (1.0 / 5.0);
  }

  const std::array<double, 4>& state() const { return v_; }

private:
  static constexpr double kVt = 8.617333262e-5 * (40.0 + 273.15);  // 27 mV at 40 °C

  inline void derivs(const std::array<double, 4>& v, std::array<double, 4>& dv,
                     double omega, double iAbc, double ff, double driveV) const {
    const double vi  = ff - v[3] * (1.0 / 23.0);
    const double res = 33e3 * iAbc * std::tanh(vi / (2.0 * kVt));
    double vin = driveV + res;
    for (int k = 0; k < 4; ++k) {
      const double sum = vin + v[k];
      dv[k] = -omega * sum * (1.0 + 0.01 * sum);
      vin = v[k];
    }
  }

  inline void rk4(double h, double omega, double iAbc, double ff, double driveV) {
    std::array<double, 4> k1, k2, k3, k4, t;
    derivs(v_, k1, omega, iAbc, ff, driveV);
    for (int i = 0; i < 4; ++i) t[i] = v_[i] + 0.5 * h * k1[i];
    derivs(t, k2, omega, iAbc, ff, driveV);
    for (int i = 0; i < 4; ++i) t[i] = v_[i] + 0.5 * h * k2[i];
    derivs(t, k3, omega, iAbc, ff, driveV);
    for (int i = 0; i < 4; ++i) t[i] = v_[i] + h * k3[i];
    derivs(t, k4, omega, iAbc, ff, driveV);
    for (int i = 0; i < 4; ++i) v_[i] += (h / 6.0) * (k1[i] + 2.0 * k2[i] + 2.0 * k3[i] + k4[i]);
  }

  double rate_ = 176400.0, dt_ = 1.0 / 176400.0, ffCoeff_ = 0.0, ffLp_ = 0.0;
  std::array<double, 4> v_{};
};

// The drive stage in front of Ripples: what the Electron's ladder did with
// its input tanh, now explicit.
//   y = tanh(g·x) · tanh(1)/tanh(g),   g = 2^(4·drive − 1)
// drive 0 → g = 0.5 (nearly linear), 0.25 → g = 1, which is exactly the
// Electron's tanh(x) (its voices were levelled through it), 1 → g = 8.
// Full-scale peaks always land at ±tanh(1) = ±0.76, whatever the drive.
inline double driveStage(double x, double drive) {
  const double g = std::exp2(4.0 * clamp(drive, 0.0, 1.0) - 1.0);
  return std::tanh(g * x) * (0.7615941559557649 / std::tanh(g));
}

} // namespace le
