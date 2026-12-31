#pragma once
// Carrier shapes, all from one phase accumulator (CEM3340-style saw core),
// with 4-point polyBLEP / polyBLAMP band-limiting. Shared by the TZFM
// carrier and the supersaw.
#include <cmath>
#include "Common.h"
#include "PolyBlep.h"

namespace le {

// ── Carrier shapes, all from one phase accumulator ────────────────────
inline double naiveTri(double p) { return p < 0.5 ? 4.0 * p - 1.0 : 3.0 - 4.0 * p; }

inline double sineShape(double p) {
  // Exact sine, phase-aligned with the triangle (both −1 at phase 0).
  return std::sin(0.5 * kPi * naiveTri(p));
}
inline double triShape(double p, double dt) {
  // Slope changes by +8 (per cycle) at phase 0 and −8 at phase 0.5;
  // per sample that is ±8·dt.
  double t = naiveTri(p);
  t += 8.0 * dt * blampAtPhase(p, 0.0, dt);
  t -= 8.0 * dt * blampAtPhase(p, 0.5, dt);
  return t;
}
inline double sawShape(double p, double dt) {
  double s = 2.0 * p - 1.0;              // step of −2 at phase 0
  s -= 2.0 * blepAtPhase(p, 0.0, dt);
  return s;
}
inline double squareShape(double p, double dt) {
  double s = p < 0.5 ? 1.0 : -1.0;       // +2 at phase 0, −2 at phase 0.5
  s += 2.0 * blepAtPhase(p, 0.0, dt);
  s -= 2.0 * blepAtPhase(p, 0.5, dt);
  return s;
}

inline double carrierSample(double p, double dt, double morph) {
  const double m = clamp(morph, 0.0, 3.0);
  const int idx = (m >= 2.0) ? 2 : static_cast<int>(m);
  const double frac = m - idx;
  if (frac < 1e-4) {
    switch (idx) {
      case 0:  return sineShape(p);
      case 1:  return triShape(p, dt);
      default: return sawShape(p, dt);
    }
  }
  if (idx == 2 && frac > 0.9999) return squareShape(p, dt);
  double a, b;
  switch (idx) {
    case 0:  a = sineShape(p);    b = triShape(p, dt);    break;
    case 1:  a = triShape(p, dt); b = sawShape(p, dt);    break;
    default: a = sawShape(p, dt); b = squareShape(p, dt); break;
  }
  return a + frac * (b - a);
}

} // namespace le
