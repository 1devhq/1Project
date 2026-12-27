// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "../runtime/adaptive.h"

int main(void)
{
	struct oneproject_recipe r = { 65539, ~0ULL - 19, 123456789 };
	__u64 *oracle = malloc(r.count * sizeof(*oracle));
	__u64 buf[131];
	assert(oracle);
	for (unsigned rounds = 0; rounds <= 64; rounds += 8) {
		for (unsigned i = 0; i < r.count; i++)
			oracle[i] = op_compute(&r, i, rounds);
		for (size_t budget = 256; budget <= 1048576; budget *= 4) {
			struct op_adaptive *a = op_adaptive_create(&r, budget, rounds);
			struct op_adaptive_stats s;
			assert(a);
			for (unsigned i = 0; i < r.count; i++) {
				__u64 v;
				assert(!op_adaptive_read(a, i, &v));
				assert(v == oracle[i]);
			}
			for (unsigned i = 0; i < 4096; i++) {
				size_t first = ((size_t)i * 15731) % (r.count - 131);
				assert(!op_adaptive_read_range(a, first, buf, 131));
				for (unsigned j = 0; j < 131; j++)
					assert(buf[j] == oracle[first + j]);
			}
			assert(!op_adaptive_read_range(a, r.count - 3, buf, 3));
			for (unsigned j = 0; j < 3; j++)
				assert(buf[j] == oracle[r.count - 3 + j]);
			op_adaptive_get_stats(a, &s);
			assert(s.allocated_bytes <= budget);
			assert(s.reads == s.hits + s.computed);
			assert(s.generated >= s.computed);
			op_adaptive_destroy(a);
		}
	}
	free(oracle);
	puts("v0.4: PASS (full-array oracle, range and stream transitions, tail block, budgets)");
}
