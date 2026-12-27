/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ONEPROJECT_RECIPE_V5_H
#define ONEPROJECT_RECIPE_V5_H

#include "recipe.h"

#define ONEPROJECT_V5_MAX_ROUNDS 64U
struct oneproject_recipe_v5 {
	struct oneproject_recipe recipe;
	__u32 rounds;
	__u32 reserved;
};
#define ONEPROJECT_SET_RECIPE_V5 _IOW('O', 0x02, struct oneproject_recipe_v5)

/* Scalar unsigned arithmetic; safe in kernel context (no FPU/SIMD state). */
static inline __u64 oneproject_mix_step_v5(__u64 v)
{
	v ^= v >> 30;
	v *= 0xbf58476d1ce4e5b9ULL;
	v ^= v >> 27;
	v *= 0x94d049bb133111ebULL;
	v ^= v >> 31;
	return v + 0x9e3779b97f4a7c15ULL;
}

static inline __u64 oneproject_fill_v5(const struct oneproject_recipe *r,
		__u64 first, __u64 *out, __u64 capacity, unsigned rounds)
{
	__u64 count, n;

	if (first >= r->count || rounds > ONEPROJECT_V5_MAX_ROUNDS)
		return 0;
	if (!rounds)
		return oneproject_fill(r, first, out, capacity);
	n = r->count - first;
	if (n > capacity)
		n = capacity;
	count = n;
	while (count >= 4) {
		__u64 a = oneproject_value(r, first);
		__u64 b = oneproject_value(r, first + 1);
		__u64 c = oneproject_value(r, first + 2);
		__u64 d = oneproject_value(r, first + 3);
		unsigned k;

		for (k = 0; k < rounds; k++) {
			a = oneproject_mix_step_v5(a);
			b = oneproject_mix_step_v5(b);
			c = oneproject_mix_step_v5(c);
			d = oneproject_mix_step_v5(d);
		}
		out[0] = a;
		out[1] = b;
		out[2] = c;
		out[3] = d;
		first += 4;
		out += 4;
		count -= 4;
	}
	while (count--) {
		__u64 v = oneproject_value(r, first++);
		unsigned k;

		for (k = 0; k < rounds; k++)
			v = oneproject_mix_step_v5(v);
		*out++ = v;
	}
	return n;
}
#endif
