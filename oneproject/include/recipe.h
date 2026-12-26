/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ONEPROJECT_RECIPE_H
#define ONEPROJECT_RECIPE_H

#include <linux/types.h>
#include <linux/ioctl.h>

/* Native-endian unsigned 64-bit samples. Arithmetic wraps modulo 2^64. */
struct oneproject_recipe {
	__u64 count;
	__u64 base;
	__u64 stride;
};

#define ONEPROJECT_SET_RECIPE _IOW('O', 0x01, struct oneproject_recipe)
#define ONEPROJECT_MAX_BYTES (1ULL << 30)

static inline __u64 oneproject_value(const struct oneproject_recipe *r, __u64 index)
{
	return r->base + index * r->stride;
}

/* Return the number of elements generated. The caller zeroes page padding. */
static inline __u64 oneproject_fill(const struct oneproject_recipe *r,
				   __u64 first, __u64 *out, __u64 capacity)
{
	__u64 n, i;

	if (first >= r->count)
		return 0;
	n = r->count - first;
	if (n > capacity)
		n = capacity;
	for (i = 0; i < n; i++)
		out[i] = oneproject_value(r, first + i);
	return n;
}
#endif
