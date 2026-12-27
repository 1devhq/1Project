/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ONEPROJECT_ID24_NATIVE_EVAL_H
#define ONEPROJECT_ID24_NATIVE_EVAL_H

#include "id24_native.h"

#define ONEPROJECT_SHORT_READ_MAX 512U
#define ONEPROJECT_SHORT_READ_WORDS (ONEPROJECT_SHORT_READ_MAX / 8 + 1)

/* Shared kernel/userspace evaluator. Validate the entire request before
 * mutation; interleave independent scalar chains without FPU state. */
static inline int oneproject_gather_v5(const struct oneproject_recipe_v5 *cfg,
		__u64 *indices, unsigned int count)
{
	unsigned int i;
	const struct oneproject_recipe *r = &cfg->recipe;
	const unsigned int rounds = cfg->rounds;

	if (!count || count > ONEPROJECT_GATHER_MAX || rounds > ONEPROJECT_V5_MAX_ROUNDS)
		return -1;
	for (i = 0; i < count; i++)
		if (indices[i] >= r->count)
			return -1;
	if (!rounds) {
		for (i = 0; i < count; i++)
			indices[i] = oneproject_value(r, indices[i]);
		return 0;
	}
	for (i = 0; i + 4 <= count; i += 4) {
		__u64 a = oneproject_value(r, indices[i]);
		__u64 b = oneproject_value(r, indices[i+1]);
		__u64 c = oneproject_value(r, indices[i+2]);
		__u64 d = oneproject_value(r, indices[i+3]);
		unsigned int k;

		for (k = 0; k < rounds; k++) {
			a = oneproject_mix_step_v5(a);
			b = oneproject_mix_step_v5(b);
			c = oneproject_mix_step_v5(c);
			d = oneproject_mix_step_v5(d);
		}
		indices[i] = a;
		indices[i+1] = b;
		indices[i+2] = c;
		indices[i+3] = d;
	}
	for (; i < count; i++) {
		__u64 v = oneproject_value(r, indices[i]);
		unsigned int k;

		for (k = 0; k < rounds; k++)
			v = oneproject_mix_step_v5(v);
		indices[i] = v;
	}
	return 0;
}

/* Prepare exact native-endian bytes for an ordinary short read. Caller
 * supplies a fixed 65-word buffer, then copies n bytes at *offset.
 * Returns -1 invalid input, 0 EOF, otherwise the number of bytes. */
static inline int oneproject_short_read_v5(const struct oneproject_recipe_v5 *cfg,
		__u64 pos, unsigned int requested, __u64 *values, unsigned int *offset)
{
	__u64 size;
	unsigned int n, words;

	if (requested > ONEPROJECT_SHORT_READ_MAX ||
	    cfg->recipe.count > ONEPROJECT_MAX_BYTES / 8 ||
	    cfg->rounds > ONEPROJECT_V5_MAX_ROUNDS)
		return -1;
	size = cfg->recipe.count * 8;
	if (!requested || pos >= size)
		return 0;
	n = requested;
	if (n > size - pos)
		n = size - pos;
	*offset = pos % 8;
	words = (n + *offset + 7) / 8;
	if (oneproject_fill_v5(&cfg->recipe, pos / 8, values, words, cfg->rounds) != words)
		return -1;
	return n;
}
#endif
