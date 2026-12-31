#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <le/PolyBlep.h>
#include <cmath>

using namespace le;
using Catch::Matchers::WithinAbs;

// The residual polynomials must be the integral (and double integral) of
// the cubic B-spline minus the ideal step / ramp. Check continuity at the
// joins, the end conditions, and antisymmetry/symmetry numerically.

TEST_CASE("blep4 is continuous, antisymmetric and vanishes at ±2") {
  // Continuous everywhere except at 0, where it carries the unit step itself.
  for (double d : {-2.0, -1.0, 1.0, 2.0}) {
    const double l = blep4(d - 1e-9), r = blep4(d + 1e-9);
    CHECK_THAT(l - r, WithinAbs(0.0, 1e-6));
  }
  CHECK_THAT(blep4(-1e-9) - blep4(1e-9), WithinAbs(1.0, 1e-6));
  CHECK_THAT(blep4(-2.0), WithinAbs(0.0, 1e-12));
  CHECK_THAT(blep4( 2.0), WithinAbs(0.0, 1e-12));
  CHECK_THAT(blep4(0.0 - 1e-12), WithinAbs( 0.5, 1e-9));
  CHECK_THAT(blep4(0.0 + 1e-12), WithinAbs(-0.5, 1e-9));
  for (double d = -1.99; d < 2.0; d += 0.013)
    CHECK_THAT(blep4(d) + blep4(-d), WithinAbs(0.0, 1e-12));
}

TEST_CASE("blamp4 is the integral of blep4, symmetric, vanishes at ±2") {
  // Numeric integral of blep4 from -2 should reproduce blamp4.
  double acc = 0.0;
  const double h = 1e-4;
  for (double d = -2.0; d < 2.0; d += h) {
    acc += 0.5 * (blep4(d) + blep4(d + h)) * h;
    if (std::fmod(d + 2.0, 0.25) < h) CHECK_THAT(acc, WithinAbs(blamp4(d + h), 2e-4));
  }
  CHECK_THAT(blamp4(-2.0), WithinAbs(0.0, 1e-12));
  CHECK_THAT(blamp4( 2.0), WithinAbs(0.0, 1e-12));
  for (double d = -1.99; d < 2.0; d += 0.013)
    CHECK_THAT(blamp4(d) - blamp4(-d), WithinAbs(0.0, 1e-12));
  for (double d : {-1.0, 0.0, 1.0}) {
    CHECK_THAT(blamp4(d - 1e-9) - blamp4(d + 1e-9), WithinAbs(0.0, 1e-6));
  }
}
