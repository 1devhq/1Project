/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ONEPROJECT_CACHE_H
#define ONEPROJECT_CACHE_H
#include <stddef.h>
#include "../include/recipe.h"

#define OP_TILE_VALUES 512U
struct op_cache;
struct op_cache_stats {
	__u64 hits, misses, evictions, generated_values;
	size_t resident_tiles, capacity_tiles, allocated_bytes;
};

/* Optional deterministic nonlinear mixing; rounds=0 is the kernel affine ABI.
 * A repeatable synthetic workload, not a cryptographic hash or RNG. */
#define OP_MAX_ROUNDS 64U
static inline __u64 op_compute(const struct oneproject_recipe *r, __u64 index,
			       unsigned rounds)
{
	__u64 v = oneproject_value(r, index);
	for (unsigned i = 0; i < rounds; i++) {
		v ^= v >> 30;
		v *= 0xbf58476d1ce4e5b9ULL;
		v ^= v >> 27;
		v *= 0x94d049bb133111ebULL;
		v ^= v >> 31;
		v += 0x9e3779b97f4a7c15ULL;
	}
	return v;
}

/* Immutable recipe; bounded, direct-mapped cache. Single-threaded. */
struct op_cache *op_cache_create(const struct oneproject_recipe *, size_t tiles);
struct op_cache *op_cache_create_mixed(const struct oneproject_recipe *,
                                       size_t tiles, unsigned rounds);
void op_cache_destroy(struct op_cache *);
int op_cache_read(struct op_cache *, __u64 index, __u64 *value);
void op_cache_get_stats(const struct op_cache *, struct op_cache_stats *);
#endif
