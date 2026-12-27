// SPDX-License-Identifier: GPL-2.0-only
#define _GNU_SOURCE
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>
#include "../include/recipe_v5.h"
#include "../runtime/cache.h"

static void oracle_test(void)
{
	struct oneproject_recipe r = { 509, ~0ULL - 7, 17 };
	__u64 out[515];
	for (unsigned rounds = 0; rounds <= 64; rounds++) {
		for (unsigned first = 0; first <= 510; first += 3) {
			__u64 n = first >= r.count ? 0 : r.count - first;
			memset(out, 0, sizeof(out));
			assert(oneproject_fill_v5(&r, first, out, 515, rounds) == n);
			for (__u64 j = 0; j < n; j++)
				assert(out[j] == op_compute(&r, first + j, rounds));
			assert(out[n] == 0);
		}
	}
	puts("shared v0.5 evaluator: PASS (all rounds, tails, overflow)");
}

int main(int argc, char **argv)
{
	oracle_test();
	if (argc == 2 && !strcmp(argv[1], "--oracle-only"))
		return 0;
	long ps = sysconf(_SC_PAGESIZE);
	assert(ps > 0);
	size_t length = (size_t)ps * 2;
	struct oneproject_recipe_v5 cfg = { { length / 8 - 3, ~0ULL - 7, 17 }, 16, 0 };
	int fd = open("/dev/oneproject-memory", O_RDWR | O_CLOEXEC);
	if (fd < 0) {
		perror("open /dev/oneproject-memory");
		return 1;
	}
	assert(ioctl(fd, ONEPROJECT_SET_RECIPE_V5, &cfg) == 0);
	__u64 *p = mmap(NULL, length, PROT_READ, MAP_SHARED, fd, 0);
	assert(p != MAP_FAILED);
	for (__u64 j = 0; j < cfg.recipe.count; j++)
		assert(p[j] == op_compute(&cfg.recipe, j, cfg.rounds));
	for (__u64 j = cfg.recipe.count; j < length / 8; j++)
		assert(p[j] == 0);
	assert(mprotect(p, length, PROT_READ | PROT_WRITE) == -1);
	cfg.rounds = 65;
	assert(ioctl(fd, ONEPROJECT_SET_RECIPE_V5, &cfg) == -1 && errno == EINVAL);
	cfg.rounds = 16; cfg.reserved = 1;
	assert(ioctl(fd, ONEPROJECT_SET_RECIPE_V5, &cfg) == -1 && errno == EINVAL);
	cfg.reserved = 0;
	assert(ioctl(fd, ONEPROJECT_SET_RECIPE, &cfg.recipe) == 0);
	__u64 *q = mmap(NULL, length, PROT_READ, MAP_SHARED, fd, 0);
	assert(q != MAP_FAILED);
	assert(q[1] == oneproject_value(&cfg.recipe, 1));
	assert(p[1] == op_compute(&cfg.recipe, 1, 16));
	assert(munmap(q, length) == 0 && munmap(p, length) == 0);
	assert(close(fd) == 0);
	puts("kernel v0.5: PASS (mixed faults, padding, ABI, snapshot, permissions)");
}
