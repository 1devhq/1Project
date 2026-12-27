// SPDX-License-Identifier: GPL-2.0-only
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <err.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <time.h>
#include <unistd.h>
#include "../include/recipe_v5.h"
#include "../runtime/cache.h"

#define READS 200000U
static double now(void)
{
	struct timespec t;
	if (clock_gettime(CLOCK_MONOTONIC, &t))
		err(1, "clock_gettime");
	return t.tv_sec + t.tv_nsec / 1e9;
}

static __u64 index_at(unsigned i, __u64 count, int random, __u64 *state)
{
	if (!random)
		return i;
	*state ^= *state << 13;
	*state ^= *state >> 7;
	*state ^= *state << 17;
	return *state % count;
}

int main(int argc, char **argv)
{
	if (argc != 5)
		errx(2, "usage: %s 8|32|128 sequential|random full|window 0|16", argv[0]);
	int mib = atoi(argv[1]), random = !strcmp(argv[2], "random");
	int window = !strcmp(argv[3], "window"), rounds = atoi(argv[4]);
	if ((mib != 8 && mib != 32 && mib != 128) ||
	    (!random && strcmp(argv[2], "sequential")) ||
	    (!window && strcmp(argv[3], "full")) || (window && random) ||
	    (rounds != 0 && rounds != 16))
		errx(2, "invalid workload");
	long ps = sysconf(_SC_PAGESIZE);
	if (ps <= 0)
		errx(1, "page size");
	struct oneproject_recipe_v5 cfg = {
		{(__u64)mib * 1024 * 1024 / 8, 123, 37}, (unsigned)rounds, 0
	};
	size_t bytes = window ? ((READS*8 + (size_t)ps-1)/(size_t)ps)*(size_t)ps :
				cfg.recipe.count*8;
	__u64 expected = 0, sum = 0, seed = 0x9e3779b97f4a7c15ULL;
	for (unsigned i = 0; i < READS; i++)
		expected += op_compute(&cfg.recipe, index_at(i, cfg.recipe.count,
							    random, &seed), cfg.rounds);
	int fd = open("/dev/oneproject-memory", O_RDWR | O_CLOEXEC);
	if (fd < 0)
		err(1, "open");
	if (ioctl(fd, ONEPROJECT_SET_RECIPE_V5, &cfg))
		err(1, "ioctl");
	double start = now();
	void *ptr = mmap(NULL, bytes, PROT_READ, MAP_SHARED, fd, 0);
	if (ptr == MAP_FAILED)
		err(1, "mmap");
	double init = now() - start;
	struct rusage before, after;
	if (getrusage(RUSAGE_SELF, &before))
		err(1, "getrusage");
	const volatile __u64 *p = ptr;
	seed = 0x9e3779b97f4a7c15ULL;
	start = now();
	for (unsigned i = 0; i < READS; i++)
		sum += p[index_at(i, cfg.recipe.count, random, &seed)];
	double access = now() - start;
	if (getrusage(RUSAGE_SELF, &after))
		err(1, "getrusage");
	if (sum != expected)
		errx(1, "checksum mismatch");
	if (munmap(ptr, bytes) || close(fd))
		err(1, "cleanup");
	printf("v53 %dMiB %s %s rounds=%d mapped=%zu init=%.3f ms access=%.3f ms total=%.3f ms minor=%ld major=%ld checksum=%" PRIu64 "\n",
	       mib, argv[2], argv[3], rounds, bytes, init*1000, access*1000,
	       (init+access)*1000, after.ru_minflt-before.ru_minflt,
	       after.ru_majflt-before.ru_majflt, (uint64_t)sum);
	return 0;
}
