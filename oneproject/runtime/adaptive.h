/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ONEPROJECT_ADAPTIVE_H
#define ONEPROJECT_ADAPTIVE_H
#include "cache.h"

enum op_adaptive_mode { OP_DIRECT, OP_SPARSE, OP_DENSE, OP_BYPASS, OP_HOT };
struct op_adaptive;
struct op_adaptive_stats {
	__u64 reads, hits, computed, evictions, bypass_reads, transitions, generated;
	size_t allocated_bytes, budget_bytes;
	enum op_adaptive_mode mode;
};
/* Budget covers requested allocations, including metadata, excluding allocator
 * bookkeeping. Immutable recipes; one caller at a time. */
struct op_adaptive *op_adaptive_create(const struct oneproject_recipe *,
				      size_t budget, unsigned rounds);
void op_adaptive_destroy(struct op_adaptive *);
int op_adaptive_read(struct op_adaptive *, __u64 index, __u64 *out);
int op_adaptive_read_range(struct op_adaptive *, __u64 first, __u64 *out,
			  size_t count);
void op_adaptive_get_stats(const struct op_adaptive *, struct op_adaptive_stats *);
#endif
