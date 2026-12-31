#pragma once
// The Little Elephant — DSP core, shared definitions.
// Rules for everything under le/: no allocation after prepare(), no locks,
// no I/O, double precision wherever a value accumulates (phases, filter
// states), float on the signal path.

#include <cmath>
#include <cstdint>
#include <algorithm>

#if defined(__SSE__) || defined(_M_X64) || defined(__x86_64__)
  #include <xmmintrin.h>
  #include <pmmintrin.h>
  #define LE_X86 1
#elif defined(__aarch64__) || defined(_M_ARM64)
  #define LE_ARM64 1
#endif

namespace le {

constexpr double kPi    = 3.14159265358979323846;
constexpr double kTwoPi = 6.28318530717958647692;

template <typename T> inline T clamp(T x, T lo, T hi) { return x < lo ? lo : (x > hi ? hi : x); }

inline double midiToHz(double midi) { return 440.0 * std::exp2((midi - 69.0) / 12.0); }
inline double hzToMidi(double hz)   { return 69.0 + 12.0 * std::log2(hz / 440.0); }

// One-pole coefficient for a time constant in seconds at a given rate.
inline double onePoleCoeff(double tauSeconds, double sampleRate) {
  if (tauSeconds <= 0.0) return 1.0;
  return 1.0 - std::exp(-1.0 / (tauSeconds * sampleRate));
}

// Flush denormals to zero for the lifetime of the object. Denormals make
// decaying filter states ~100x slower to compute; every audio callback
// should construct one of these at the top.
struct ScopedNoDenormals {
#if defined(LE_X86)
  unsigned int saved;
  ScopedNoDenormals() : saved(_mm_getcsr()) { _mm_setcsr(saved | 0x8040); } // FTZ | DAZ
  ~ScopedNoDenormals() { _mm_setcsr(saved); }
#elif defined(LE_ARM64)
  uint64_t saved;
  ScopedNoDenormals() {
    asm volatile("mrs %0, fpcr" : "=r"(saved));
    uint64_t v = saved | (1ull << 24); // FZ
    asm volatile("msr fpcr, %0" : : "r"(v));
  }
  ~ScopedNoDenormals() { asm volatile("msr fpcr, %0" : : "r"(saved)); }
#else
  ScopedNoDenormals() {}
#endif
};

} // namespace le
