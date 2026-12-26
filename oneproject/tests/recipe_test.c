// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdio.h>
#include <stdint.h>
#include "../include/recipe.h"

int main(void)
{
	struct oneproject_recipe r = { .count = 1003, .base = 7, .stride = 13 };
	__u64 out[512];
	__u64 i;

	assert(oneproject_fill(&r, 0, out, 512) == 512);
	for (i = 0; i < 512; i++)
		assert(out[i] == 7 + i * 13);
	assert(oneproject_fill(&r, 512, out, 512) == 491);
	for (i = 0; i < 491; i++)
		assert(out[i] == 7 + (512 + i) * 13);
	assert(oneproject_fill(&r, 1003, out, 512) == 0);
	assert(oneproject_fill(&r, UINT64_MAX, out, 512) == 0);
	assert(oneproject_fill(&r, 0, out, 0) == 0);
	r.base = UINT64_MAX;
	r.stride = 2;
	assert(oneproject_value(&r, 1) == 1);
	r.stride = 0;
	assert(oneproject_value(&r, 100) == UINT64_MAX);
	puts("recipe: PASS (bounds, tail, overflow, zero stride, sequential values)");
	return 0;
}
