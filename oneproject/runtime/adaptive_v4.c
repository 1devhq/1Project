// SPDX-License-Identifier: GPL-2.0-only
#include "adaptive.h"
#include <errno.h>
#include <stdint.h>
#include <stdlib.h>

#define VALUES 64U
#define WAYS 4U
#define WINDOW 4096U
#define BYPASS_WINDOW (2U * WINDOW)
struct block {
	__u64 tag, valid, stamp;
	__u64 data[VALUES];
};
struct op_adaptive {
	struct oneproject_recipe recipe;
	struct op_adaptive_stats stats;
	unsigned rounds, window_reads, window_hits, set_shift;
	unsigned consecutive, stream_reads;
	__u64 previous;
	size_t sets;
	__u64 low, high, hot_first, hot_count;
	__u64 *hot;
	struct block *blocks;
};

struct op_adaptive *op_adaptive_create(const struct oneproject_recipe *r,
				      size_t budget, unsigned rounds)
{
	struct op_adaptive *a;
	size_t available, needed, slots = 0;
	if (!r || !r->count || r->count > ONEPROJECT_MAX_BYTES / sizeof(__u64) ||
	    rounds > OP_MAX_ROUNDS || budget < sizeof(*a) ||
	    budget > ONEPROJECT_MAX_BYTES) {
		errno = EINVAL;
		return NULL;
	}
	a = calloc(1, sizeof(*a));
	if (!a)
		return NULL;
	a->recipe = *r;
	a->rounds = rounds;
	a->stats.budget_bytes = budget;
	a->stats.allocated_bytes = sizeof(*a);
	a->low = UINT64_MAX;
	a->previous = UINT64_MAX;
	available = (budget - sizeof(*a)) / sizeof(struct block);
	needed = (size_t)((r->count + VALUES - 1) / VALUES);
	/* Affine arithmetic is cheaper than memory indirection. Never cache it. */
	if (!rounds || !available)
		return a;
	if (needed <= available) {
		slots = needed;
		a->stats.mode = OP_DENSE;
	} else if (available >= WAYS) {
		/* Power of two sets avoid division on the hot path. */
		a->sets = 1;
		while (a->sets <= available / WAYS / 2) {
			a->sets *= 2;
			a->set_shift++;
		}
		slots = a->sets * WAYS;
		a->stats.mode = OP_SPARSE;
	} else {
		return a;
	}
	a->blocks = calloc(slots, sizeof(*a->blocks));
	if (!a->blocks) {
		/* Allocation pressure is not a correctness failure. */
		a->stats.mode = OP_DIRECT;
		return a;
	}
	a->stats.allocated_bytes += slots * sizeof(*a->blocks);
	return a;
}

void op_adaptive_destroy(struct op_adaptive *a)
{
	if (a) {
		free(a->blocks);
		free(a->hot);
		free(a);
	}
}

/* Interleave independent mixer chains to expose instruction-level parallelism.
 * This preserves unsigned wraparound and never generates beyond the recipe. */
static void fill_mixed(const struct oneproject_recipe *r, __u64 first,
		       __u64 *out, size_t count, unsigned rounds)
{
	while (count >= 8) {
		__u64 lane[8];
		for (unsigned j = 0; j < 8; j++)
			lane[j] = oneproject_value(r, first + j);
		for (unsigned k = 0; k < rounds; k++) {
			for (unsigned j = 0; j < 8; j++) {
				__u64 v = lane[j];
				v ^= v >> 30;
				v *= 0xbf58476d1ce4e5b9ULL;
				v ^= v >> 27;
				v *= 0x94d049bb133111ebULL;
				v ^= v >> 31;
				lane[j] = v + 0x9e3779b97f4a7c15ULL;
			}
		}
		for (unsigned j = 0; j < 8; j++)
			out[j] = lane[j];
		first += 8;
		out += 8;
		count -= 8;
	}
	while (count--) {
		*out++ = op_compute(r, first++, rounds);
	}
}

static void reset_window(struct op_adaptive *a)
{
	a->window_reads = a->window_hits = a->stream_reads = 0;
	a->low = UINT64_MAX;
	a->high = 0;
}

/* Keep the sparse cache allocated and use only the remaining budget for a
 * hot window: transitions never temporarily overshoot the budget. */
static void sample(struct op_adaptive *a, __u64 index, int hit)
{
	if (index < a->low) a->low = index;
	if (index > a->high) a->high = index;
	a->window_hits += hit;
	a->stream_reads += a->consecutive != 0;
	if (!(++a->window_reads % 1024)) {
		__u64 span = a->high - a->low + 1;
		size_t room = a->stats.budget_bytes - a->stats.allocated_bytes;
		/* A concentrated sample indicates a dense working set; require
		 * sufficient observed density to limit speculative generation. */
		if (a->rounds >= 4 && span <= a->window_reads * 32U &&
		    span <= room / sizeof(__u64) &&
		    a->window_hits >= a->window_reads / 128 &&
		    (a->stream_reads < a->window_reads / 2 || span <= a->window_reads / 2)) {
			a->hot = malloc((size_t)span * sizeof(*a->hot));
			if (a->hot) {
				a->hot_first = a->low;
				a->hot_count = span;
				fill_mixed(&a->recipe, a->low, a->hot, span, a->rounds);
				a->stats.generated += span;
				a->stats.allocated_bytes += span * sizeof(*a->hot);
				a->stats.mode = OP_HOT;
				a->consecutive = 0;
				a->stats.transitions++;
			}
		}
		if (a->stats.mode == OP_SPARSE &&
		    a->window_hits < a->window_reads / 32 &&
		    (a->window_reads == WINDOW || span > a->window_reads * 32U)) {
			a->stats.mode = OP_BYPASS;
			a->stats.transitions++;
		}
		if (a->window_reads == WINDOW || a->stats.mode != OP_SPARSE)
			reset_window(a);
	}
}

static inline __u64 read_valid(struct op_adaptive *a, __u64 index)
{
	struct block *b;
	__u64 tag = index / VALUES;
	unsigned offset = index % VALUES;
	__u64 bit = 1ULL << offset;
	__u64 v;
	int hit;
	a->stats.reads++;
	if (a->stats.mode == OP_HOT) {
		int inside = index >= a->hot_first && index - a->hot_first < a->hot_count;
		if (inside) {
			a->stats.hits++;
			v = a->hot[index - a->hot_first];
			a->window_hits++;
			a->consecutive = 0;
		} else {
			a->consecutive++;
			a->stats.computed++;
			a->stats.generated++;
			v = op_compute(&a->recipe, index, a->rounds);
		}
		if (++a->window_reads == WINDOW || a->consecutive >= 1024) {
			if (a->window_hits < WINDOW / 2 || a->consecutive >= 1024) {
				free(a->hot);
				a->hot = NULL;
				a->stats.allocated_bytes -= a->hot_count * sizeof(__u64);
				a->stats.mode = OP_SPARSE;
				a->stats.transitions++;
				a->consecutive = 0;
			}
			reset_window(a);
		}
		return v;
	}
	if (a->stats.mode == OP_DIRECT || a->stats.mode == OP_BYPASS) {
		if (a->stats.mode == OP_BYPASS) {
			a->stats.bypass_reads++;
			if (++a->window_reads == BYPASS_WINDOW) {
				a->window_reads = 0;
				a->stats.mode = OP_SPARSE;
				a->stats.transitions++;
			}
		}
		a->stats.computed++;
		a->stats.generated++;
		return op_compute(&a->recipe, index, a->rounds);
	}
	if (index && index - 1 == a->previous) {
		if (a->consecutive < 4)
			a->consecutive++;
	} else {
		a->consecutive = 0;
	}
	a->previous = index;
	if (a->stats.mode == OP_DENSE) {
		b = &a->blocks[tag];
	} else {
		struct block *set = &a->blocks[(tag & (a->sets - 1)) * WAYS];
		b = &set[(tag >> a->set_shift) & (WAYS - 1)];
		if (b->valid && b->tag != tag) {
			for (unsigned w = 0; w < WAYS; w++) {
				struct block *candidate = &set[w];
				if (candidate->valid && candidate->tag == tag) {
					b = candidate;
					break;
				}
				if (!candidate->valid ||
				    (b->valid && candidate->stamp < b->stamp))
					b = candidate;
			}
		}
		if (b->valid && b->tag != tag) {
			a->stats.evictions++;
			b->valid = 0;
		}
		b->tag = tag;
		b->stamp = a->stats.reads;
	}
	hit = !!(b->valid & bit);
	if (hit) {
		a->stats.hits++;
		v = b->data[offset];
	} else {
		/* Generate one value unless a detected stream justifies batching. */
		a->stats.computed++;
		if (a->consecutive >= 4 && !b->valid && !offset && a->rounds >= 4) {
			size_t n = a->recipe.count - index;
			if (n > VALUES)
				n = VALUES;
			fill_mixed(&a->recipe, index, b->data, n, a->rounds);
			b->valid = n == VALUES ? UINT64_MAX : (1ULL << n) - 1;
			a->stats.generated += n;
			v = b->data[0];
		} else {
			a->stats.generated++;
			v = op_compute(&a->recipe, index, a->rounds);
			b->data[offset] = v;
			b->valid |= bit;
		}
	}
	if (a->stats.mode == OP_SPARSE)
		sample(a, index, hit);
	return v;
}

int op_adaptive_read(struct op_adaptive *a, __u64 index, __u64 *out)
{
	if (!a || !out || index >= a->recipe.count)
		return -EINVAL;
	*out = read_valid(a, index);
	return 0;
}

int op_adaptive_read_range(struct op_adaptive *a, __u64 first, __u64 *out,
			  size_t count)
{
	if (!a || (!out && count) || first > a->recipe.count ||
	    count > a->recipe.count - first)
		return -EINVAL;
	if (a->stats.mode == OP_DIRECT) {
		if (!a->rounds)
			oneproject_fill(&a->recipe, first, out, count);
		else
			fill_mixed(&a->recipe, first, out, count, a->rounds);
		a->stats.reads += count;
		a->stats.computed += count;
		a->stats.generated += count;
	} else {
		for (size_t i = 0; i < count; i++)
			out[i] = read_valid(a, first + i);
	}
	return 0;
}

void op_adaptive_get_stats(const struct op_adaptive *a, struct op_adaptive_stats *s)
{
	if (a && s)
		*s = a->stats;
}
