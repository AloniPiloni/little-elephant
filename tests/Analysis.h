#pragma once
// Offline measurement helpers for the test harness: FFT, windowed
// spectrum in dB, and "how much energy sits off the harmonic grid",
// which is the aliasing measurement used throughout.

#include <vector>
#include <complex>
#include <cmath>
#include <algorithm>
#include <cstddef>

namespace le::test {

inline void fft(std::vector<std::complex<double>>& a) {
  const size_t n = a.size();
  for (size_t i = 1, j = 0; i < n; ++i) {
    size_t bit = n >> 1;
    for (; j & bit; bit >>= 1) j ^= bit;
    j ^= bit;
    if (i < j) std::swap(a[i], a[j]);
  }
  for (size_t len = 2; len <= n; len <<= 1) {
    const double ang = -2.0 * M_PI / static_cast<double>(len);
    const std::complex<double> wl(std::cos(ang), std::sin(ang));
    for (size_t i = 0; i < n; i += len) {
      std::complex<double> w(1.0, 0.0);
      for (size_t k = 0; k < len / 2; ++k) {
        const auto u = a[i + k], v = a[i + k + len / 2] * w;
        a[i + k] = u + v;
        a[i + k + len / 2] = u - v;
        w *= wl;
      }
    }
  }
}

// Magnitude spectrum in dB (normalised so the peak bin is 0 dB), 4-term
// Blackman–Harris window (sidelobes below −92 dB). Length must be 2^k.
inline std::vector<double> spectrumDb(const std::vector<float>& x) {
  const size_t n = x.size();
  std::vector<std::complex<double>> a(n);
  for (size_t i = 0; i < n; ++i) {
    const double t = 2.0 * M_PI * static_cast<double>(i) / static_cast<double>(n - 1);
    const double w = 0.35875 - 0.48829 * std::cos(t) + 0.14128 * std::cos(2 * t) - 0.01168 * std::cos(3 * t);
    a[i] = std::complex<double>(x[i] * w, 0.0);
  }
  fft(a);
  std::vector<double> db(n / 2);
  double peak = 1e-30;
  for (size_t i = 0; i < n / 2; ++i) { db[i] = std::abs(a[i]); peak = std::max(peak, db[i]); }
  for (double& v : db) v = 20.0 * std::log10(std::max(v, 1e-30) / peak);
  return db;
}

// Highest level (dB re peak) at any bin that is NOT within ±guardBins of
// a multiple of gridHz, ignoring everything below minHz. For a periodic
// signal with period 1/gridHz, anything found here is aliasing or noise.
struct OffGrid { double maxDb; double atHz; };
inline OffGrid maxOffGrid(const std::vector<double>& db, double sampleRate,
                          double gridHz, int guardBins, double minHz = 30.0, double maxHz = 1e9) {
  const size_t n = db.size() * 2;
  const double binHz = sampleRate / static_cast<double>(n);
  OffGrid r{-300.0, 0.0};
  for (size_t i = 0; i < db.size(); ++i) {
    const double hz = i * binHz;
    if (hz < minHz || hz > maxHz) continue;
    const double nearest = std::round(hz / gridHz) * gridHz;
    if (std::fabs(hz - nearest) <= guardBins * binHz) continue;
    if (db[i] > r.maxDb) { r.maxDb = db[i]; r.atHz = hz; }
  }
  return r;
}

inline double levelAtHz(const std::vector<double>& db, double sampleRate, double hz, int searchBins = 4) {
  const size_t n = db.size() * 2;
  const long bin = std::lround(hz * static_cast<double>(n) / sampleRate);
  double best = -300.0;
  for (long b = bin - searchBins; b <= bin + searchBins; ++b)
    if (b >= 0 && static_cast<size_t>(b) < db.size()) best = std::max(best, db[b]);
  return best;
}

} // namespace le::test
