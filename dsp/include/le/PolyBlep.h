#pragma once
// 4-point (third-order) polynomial BLEP and BLAMP residuals.
//
// The band-limited step is approximated by the integral of a cubic B-spline
// (support ±2 samples). These are the residuals — what to ADD to a naive
// waveform around a discontinuity — as a function of d, the distance in
// samples from the discontinuity (negative = before it).
//
//   blep(d):  step residual, antisymmetric, for a unit step (0 → 1).
//   blamp(d): slope-change residual, symmetric, for a unit slope change
//             (slope measured per sample).
//
// Both are exactly zero outside |d| < 2, so a discontinuity touches four
// samples: two before, two after. For discontinuities at a known phase
// (the carrier's own wraps) the "before" samples are reached by indexing
// on phase; for unscheduled ones (sync) the caller keeps a 2-sample delay.
//
// Derived from the cubic B-spline B3(t) = 2/3 − t² + |t|³/2 (|t|<1),
// (2−|t|)³/6 (1≤|t|<2); its integral F and F's integral, minus the ideal
// step / ramp. Polynomials verified numerically in tests/test_polyblep.cpp.

namespace le {

inline double blep4(double d) {
  if (d <= -2.0 || d >= 2.0) return 0.0;
  if (d < -1.0) { const double t = d + 2.0; return t * t * t * t / 24.0; }
  if (d < 0.0)  { const double t = d; const double t2 = t * t;
                  return 0.5 + (2.0 / 3.0) * t - t2 * t / 3.0 - t2 * t2 / 8.0; }
  if (d < 1.0)  { const double t = d; const double t2 = t * t;
                  return -0.5 + (2.0 / 3.0) * t - t2 * t / 3.0 + t2 * t2 / 8.0; }
  { const double t = 2.0 - d; return -(t * t * t * t) / 24.0; }
}

inline double blamp4(double d) {
  if (d <= -2.0 || d >= 2.0) return 0.0;
  if (d < -1.0) { const double t = d + 2.0; return t * t * t * t * t / 120.0; }
  if (d < 0.0)  { const double t = d; const double t2 = t * t; const double t4 = t2 * t2;
                  return 7.0 / 30.0 + 0.5 * t + t2 / 3.0 - t4 / 12.0 - t4 * t / 40.0; }
  if (d < 1.0)  { const double t = d; const double t2 = t * t; const double t4 = t2 * t2;
                  return 7.0 / 30.0 - 0.5 * t + t2 / 3.0 - t4 / 12.0 + t4 * t / 40.0; }
  { const double t = 2.0 - d; return t * t * t * t * t / 120.0; }
}

// Phase-indexed helpers for periodic discontinuities at phase `at` (0..1),
// with phase increment dt (|instantaneous freq| / rate). They evaluate the
// residual for the current sample whether it lies before or after the
// discontinuity. Valid in either direction of phase travel (TZFM), because
// the residuals' symmetry makes the correction identical for a reversed
// time axis (see docs/oscillator.md).
inline double blepAtPhase(double phase, double at, double dt) {
  double p = phase - at;
  if (p < -0.5) p += 1.0; else if (p >= 0.5) p -= 1.0; // nearest instance
  return blep4(p / dt);
}

inline double blampAtPhase(double phase, double at, double dt) {
  double p = phase - at;
  if (p < -0.5) p += 1.0; else if (p >= 0.5) p -= 1.0;
  return blamp4(p / dt);
}

} // namespace le
