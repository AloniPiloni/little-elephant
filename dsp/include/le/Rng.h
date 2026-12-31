#pragma once
// Small deterministic RNG (xoshiro128**) for the random LFO shapes, the
// string's noise burst and DUST. Seeded per instance; the plugin reseeds
// from a clock so two instances never share a sequence.
#include <cstdint>

namespace le {

class Rng {
public:
  explicit Rng(uint32_t seed = 0x9E3779B9u) { reseed(seed); }
  void reseed(uint32_t seed) {
    // splitmix32 to spread the seed over the state
    uint32_t z = seed;
    for (auto& v : s_) { z += 0x9E3779B9u; uint32_t x = z; x = (x ^ (x >> 16)) * 0x85EBCA6Bu; x = (x ^ (x >> 13)) * 0xC2B2AE35u; v = x ^ (x >> 16); }
    if ((s_[0] | s_[1] | s_[2] | s_[3]) == 0) s_[0] = 1;
  }
  inline uint32_t nextU32() {
    const uint32_t result = rotl(s_[1] * 5u, 7) * 9u;
    const uint32_t t = s_[1] << 9;
    s_[2] ^= s_[0]; s_[3] ^= s_[1]; s_[1] ^= s_[2]; s_[0] ^= s_[3];
    s_[2] ^= t; s_[3] = rotl(s_[3], 11);
    return result;
  }
  inline double uniform()  { return (nextU32() >> 8) * (1.0 / 16777216.0); }   // [0, 1)
  inline double bipolar()  { return uniform() * 2.0 - 1.0; }                   // [−1, 1)
private:
  static inline uint32_t rotl(uint32_t x, int k) { return (x << k) | (x >> (32 - k)); }
  uint32_t s_[4]{};
};

} // namespace le
