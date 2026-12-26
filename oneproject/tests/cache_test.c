// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include "../runtime/cache.h"

int main(void)
{
	struct oneproject_recipe r = { 1537, ~0ULL - 4, 17 };
	struct op_cache *c = op_cache_create(&r, 2);
	struct op_cache_stats s;
	__u64 v;
	const __u64 indices[] = {0, 511, 512, 1024, 0, 1536, 1536};
	assert(c);
	assert(!op_cache_create(&r, 0));
	for (size_t i = 0; i < sizeof(indices)/sizeof(indices[0]); i++) {
		assert(!op_cache_read(c, indices[i], &v));
		assert(v == oneproject_value(&r, indices[i]));
	}
	assert(op_cache_read(c, r.count, &v) == -EINVAL);
	assert(op_cache_read(c, 0, NULL) == -EINVAL);
	op_cache_get_stats(c, &s);
	assert(s.hits == 2 && s.misses == 5 && s.evictions == 3);
	assert(s.resident_tiles == 2 && s.generated_values == 2049);
	/* Repeated full-array scans also cross every tile boundary. */
	for (size_t pass = 0; pass < 3; pass++)
		for (__u64 i = 0; i < r.count; i++) {
			assert(!op_cache_read(c, i, &v));
			assert(v == oneproject_value(&r, i));
		}
	op_cache_destroy(c);
	assert(!op_cache_create_mixed(&r, 2, OP_MAX_ROUNDS + 1));
	c = op_cache_create_mixed(&r, 2, 16);
	assert(c);
	for (size_t pass = 0; pass < 3; pass++)
		for (__u64 i = 0; i < r.count; i++) {
			assert(!op_cache_read(c, i, &v));
			assert(v == op_compute(&r, i, 16));
		}
	op_cache_destroy(c);
	puts("cache: PASS (hits, eviction, regeneration, tail, overflow, bounds)");
}
