// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include "../runtime/adaptive.h"

static void check(struct op_adaptive *a, struct oneproject_recipe *r,
		  __u64 i, unsigned rounds)
{
	__u64 v = 0;
	assert(!op_adaptive_read(a, i, &v));
	assert(v == op_compute(r, i, rounds));
}

int main(void)
{
	struct oneproject_recipe r = { 65537, ~0ULL - 4, 17 };
	struct op_adaptive_stats s;
	struct op_adaptive *a;
	__u64 out[65], seed = 42;
	assert(!op_adaptive_create(NULL, 4096, 0));
	assert(!op_adaptive_create(&r, 0, 0));
	assert(!op_adaptive_create(&r, 4096, OP_MAX_ROUNDS + 1));
	a = op_adaptive_create(&r, 4096, 0);
	assert(a);
	assert(!op_adaptive_read_range(a, r.count - 65, out, 65));
	for (size_t i = 0; i < 65; i++)
		assert(out[i] == oneproject_value(&r, r.count - 65 + i));
	assert(!op_adaptive_read_range(a, r.count, NULL, 0));
	assert(op_adaptive_read_range(a, r.count, out, 1) == -EINVAL);
	assert(op_adaptive_read(a, r.count, out) == -EINVAL);
	assert(op_adaptive_read(a, 0, NULL) == -EINVAL);
	op_adaptive_get_stats(a, &s);
	assert(s.mode == OP_DIRECT && s.allocated_bytes < 4096 && s.computed == 65);
	op_adaptive_destroy(a);

	a = op_adaptive_create(&r, 1024 * 1024, 16);
	assert(a);
	check(a, &r, 0, 16);
	check(a, &r, r.count - 1, 16);
	check(a, &r, 0, 16);
	op_adaptive_get_stats(a, &s);
	assert(s.mode == OP_DENSE && s.hits == 1 && s.computed == 2);
	assert(s.allocated_bytes <= s.budget_bytes);
	op_adaptive_destroy(a);

	a = op_adaptive_create(&r, 4096, 16);
	assert(a);
	/* Four conflicting blocks fit in a single set without eviction. */
	for (unsigned pass = 0; pass < 3; pass++)
		for (unsigned i = 0; i < 4; i++)
			check(a, &r, i * 64, 16);
	op_adaptive_get_stats(a, &s);
	assert(s.mode == OP_SPARSE && s.hits == 8 && s.evictions == 0);
	/* Sparse/streaming access triggers bypass, then a hot phase recovers. */
	for (unsigned i = 0; i < 40000; i++) {
		seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17;
		check(a, &r, seed % r.count, 16);
	}
	op_adaptive_get_stats(a, &s);
	assert(s.bypass_reads > 0 && s.transitions > 0 && s.evictions > 0);
	for (unsigned i = 0; i < 40000; i++)
		check(a, &r, i % 32, 16);
	op_adaptive_get_stats(a, &s);
	assert((s.mode == OP_SPARSE || s.mode == OP_HOT) && s.hits > 10000);
	assert(s.hits + s.computed == s.reads && s.allocated_bytes <= s.budget_bytes);
	op_adaptive_destroy(a);

	/* Promote a stable hot range, then retire it when the working set moves. */
	a = op_adaptive_create(&r, 65536, 16);
	assert(a);
	for (unsigned i = 0; i < 8192; i++)
		check(a, &r, 1000 + i % 128, 16);
	op_adaptive_get_stats(a, &s);
	assert(s.mode == OP_HOT && s.generated > s.computed && s.hits > 7000);
	assert(s.allocated_bytes <= s.budget_bytes);
	for (unsigned i = 0; i < 4096; i++)
		check(a, &r, 30000 + i, 16);
	op_adaptive_get_stats(a, &s);
	assert(s.mode != OP_HOT && s.hits + s.computed == s.reads);
	assert(s.allocated_bytes <= s.budget_bytes);
	op_adaptive_destroy(a);
	/* Cross-mode differential checks, including budgets below one block. */
	for (size_t budget = 256; budget <= 1048576; budget *= 4) {
		for (unsigned rounds = 0; rounds <= 64; rounds += 16) {
			a = op_adaptive_create(&r, budget, rounds);
			assert(a);
			for (unsigned i = 0; i < 2000; i++) {
				seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17;
				check(a, &r, seed % r.count, rounds);
			}
			assert(!op_adaptive_read_range(a, r.count - 65, out, 65));
			for (unsigned i = 0; i < 65; i++)
				assert(out[i] == op_compute(&r, r.count - 65 + i, rounds));
			op_adaptive_get_stats(a, &s);
			assert(s.allocated_bytes <= budget && s.hits + s.computed == s.reads);
			op_adaptive_destroy(a);
		}
	}
	puts("adaptive: PASS (direct, dense, sparse, collisions, bypass, recovery, budget, ranges)");
}
