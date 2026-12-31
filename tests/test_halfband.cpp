#include <catch2/catch_test_macros.hpp>
#include <le/Halfband.h>
#include <le/Oversampler.h>
#include "Analysis.h"

using namespace le;

// Impulse response of a 2x decimator stage seen at its INPUT rate: feed an
// impulse and then zeros one input sample at a time (pairing with zero),
// and measure the frequency response.
template <int N>
static std::vector<double> responseDb(double beta, size_t fftLen) {
  Halfband2x<N> f;
  f.prepare(beta);
  std::vector<float> h(fftLen, 0.0f);
  // Read the taps directly; the frequency response is what matters here.
  for (int i = 0; i < N; ++i) h[i] = static_cast<float>(f.tap(i));
  std::vector<std::complex<double>> a(fftLen);
  for (size_t i = 0; i < fftLen; ++i) a[i] = {h[i], 0.0};
  test::fft(a);
  std::vector<double> db(fftLen / 2);
  for (size_t i = 0; i < db.size(); ++i) db[i] = 20.0 * std::log10(std::max(std::abs(a[i]), 1e-30));
  return db;
}

TEST_CASE("stage B half-band: passband to 0.2385 fs_in flat, stopband from 0.2630 fs_in below -100 dB") {
  const size_t L = 1 << 16;
  auto db = responseDb<Decimator::kStageBTaps>(10.3, L);
  double passMin = 0, passMax = -1e9, stopMax = -1e9;
  for (size_t i = 0; i < db.size(); ++i) {
    const double f = static_cast<double>(i) / L;   // fraction of input rate
    if (f <= 0.2385) { passMin = std::min(passMin, db[i]); passMax = std::max(passMax, db[i]); }
    if (f >= 0.2630) stopMax = std::max(stopMax, db[i]);
  }
  INFO("passband ripple " << passMin << " .. " << passMax << " dB, stopband max " << stopMax << " dB");
  CHECK(passMin > -0.01);
  CHECK(passMax <  0.01);
  CHECK(stopMax < -100.0);
}

TEST_CASE("stage A half-band: below -70 dB from 0.375 fs_in (the band that would fold into 0..fs/8)") {
  const size_t L = 1 << 16;
  auto db = responseDb<Decimator::kStageATaps>(7.0, L);
  double passMin = 0, stopMax = -1e9;
  for (size_t i = 0; i < db.size(); ++i) {
    const double f = static_cast<double>(i) / L;
    if (f <= 0.125) passMin = std::min(passMin, db[i]);
    if (f >= 0.375) stopMax = std::max(stopMax, db[i]);
  }
  INFO("passband min " << passMin << " dB, stopband max " << stopMax << " dB");
  CHECK(passMin > -0.01);
  CHECK(stopMax < -70.0);
}

TEST_CASE("4x decimator passes a 1 kHz sine at unity and reports its latency") {
  Decimator d; d.prepare(4);
  const double fs = 44100.0, osr = fs * 4;
  std::vector<float> out(8192);
  float in[4];
  for (size_t i = 0; i < out.size(); ++i) {
    for (int k = 0; k < 4; ++k) in[k] = static_cast<float>(std::sin(2 * M_PI * 1000.0 * (4 * i + k) / osr));
    out[i] = d.process(in);
  }
  double peak = 0; for (size_t i = 4096; i < out.size(); ++i) peak = std::max(peak, (double) std::fabs(out[i]));
  CHECK(peak > 0.999); CHECK(peak < 1.001);
  CHECK(d.latencySamples() > 60.0); CHECK(d.latencySamples() < 80.0);
}
