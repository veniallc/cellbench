#ifndef CB_RNG_H
#define CB_RNG_H
#include <stdint.h>
void cb_rng_seed(uint64_t s0, uint64_t s1, uint64_t s2, uint64_t s3);
uint64_t cb_rng_u64(void);
int cb_rng_from_getrandom(uint64_t out[4]);
#endif
