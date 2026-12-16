// Small fast random numbers. The state is a single number, so a sequence can start from anything.
#ifndef RANDOM_H
#define RANDOM_H

#include <stdint.h>

static inline uint64_t mix(uint64_t z) {
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
}
static inline uint32_t rnd_u32(uint64_t *rng) { return (uint32_t)(mix(*rng += 0x9E3779B97F4A7C15ull) >> 32); }  // splitmix64
static inline float rnd(uint64_t *rng) { return (float)(rnd_u32(rng) >> 8) / 16777216.0f; }
static inline float rnd_range(uint64_t *rng, float a, float b) { return a + (b - a) * rnd(rng); }
static inline int rnd_int(uint64_t *rng, int n) { return (int)(rnd_u32(rng) % (uint32_t)n); }

#endif
