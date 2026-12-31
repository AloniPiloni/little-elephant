#pragma once
// TIMBRE: the modulator's wavefolder, ported from the Electron Elephant.
// Triangle-reflection fold (the DaisySP Wavefolder shape) with drive
// 1 + 1.5·amount, followed by a mild rational soft clip that only acts
// above 96 % to round the peaks. Pure functions; no state.

#include <cmath>

namespace le {

// DaisySP SoftClip: identity below `thresh`, rational curve above.
inline double softClip(double x, double thresh) {
  const double val = std::fabs(x);
  if (val <= thresh) return x;
  double out;
  if (val >= 1.0) out = (thresh + 1.0) * 0.5;
  else {
    const double t = (val - thresh) / (1.0 - thresh);
    out = thresh + (val - thresh) / (1.0 + t * t);
  }
  return x < 0.0 ? -out : out;
}

// Reflect v back into [-1, 1] (period-4 triangle). Closed form instead of
// the Elephant's 16-iteration loop; identical result.
inline double foldTriangle(double v) {
  double t = std::fmod(v + 1.0, 4.0);
  if (t < 0.0) t += 4.0;
  return t < 2.0 ? t - 1.0 : 3.0 - t;
}

inline double timbreFold(double x, double amount) {
  if (amount <= 0.0) return x;
  // Below 1 % the folder fades in, so sweeping TIMBRE up from zero has no step
  // (the folded signal at 1 % already differs from the dry one by its gain and soft clip).
  if (amount < 0.01) return x + (amount * 100.0) * (softClip(foldTriangle(x * 1.015), 0.96) - x);
  return softClip(foldTriangle(x * (1.0 + amount * 1.5)), 0.96);
}

} // namespace le
