// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "../runtime/adaptive.h"

static size_t live, calls, fail_at;
void *__real_malloc(size_t);
void *__real_calloc(size_t, size_t);
void __real_free(void *);

void *__wrap_malloc(size_t n)
{
	if (++calls == fail_at)
		return NULL;
	void *p = __real_malloc(n);
	if (p)
		live++;
	return p;
}

void *__wrap_calloc(size_t n, size_t size)
{
	if (++calls == fail_at)
		return NULL;
	void *p = __real_calloc(n, size);
	if (p)
		live++;
	return p;
}

void __wrap_free(void *p)
{
	if (p) {
		assert(live);
		live--;
	}
	__real_free(p);
}

int main(void)
{
	struct oneproject_recipe r = {65537, 123, 37};
	for (size_t fault = 0; fault <= 5; fault++) {
		calls = 0;
		fail_at = fault;
		struct op_adaptive *a = op_adaptive_create(&r, 65536, 16);
		if (a) {
			for (unsigned i = 0; i < 30000; i++) {
				__u64 index = i < 10000 ? i % 128 :
					 i < 20000 ? i * 197ULL % r.count : i % 128;
				__u64 v;
				assert(!op_adaptive_read(a, index, &v));
				assert(v == op_compute(&r, index, 16));
			}
			op_adaptive_destroy(a);
		} else {
			assert(fault == 1);
		}
		assert(live == 0);
	}
	puts("v0.5 allocation balance: PASS (allocation failures, transitions, cleanup)");
}
