// SPDX-License-Identifier: GPL-2.0-only
#define _POSIX_C_SOURCE 200809L
#include <fcntl.h>
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#include "../include/recipe_v5.h"
#include "../runtime/cache.h"

static double now(void)
{
	struct timespec t;
	if (clock_gettime(CLOCK_MONOTONIC, &t)) {
		perror("clock_gettime");
		exit(1);
	}
	return t.tv_sec + t.tv_nsec / 1e9;
}

static __u64 index_at(__u64 i, __u64 count, int pattern, __u64 *state)
{
	if (pattern == 0)
		return i % count;
	*state ^= *state << 13;
	*state ^= *state >> 7;
	*state ^= *state << 17;
	if ((pattern == 2 || (pattern == 3 && (i / 65536) % 2)) && count > 32768)
		count = 32768;
	return *state % count;
}

int main(void)
{
	const char *labels[] = {"sequential", "random", "hot", "phased"};
	int fd = open("/dev/oneproject-memory", O_RDWR | O_CLOEXEC);
	if (fd < 0) {
		perror("open /dev/oneproject-memory");
		return 1;
	}
	for (unsigned workload = 0; workload < 5; workload++) {
		int pattern = workload == 4 ? 1 : (int)workload;
		struct oneproject_recipe_v5 cfg = {
			{workload == 4 ? 16777216 : 1048576, 123, 37},
			workload == 4 ? 0 : 16, 0
		};
		size_t bytes = cfg.recipe.count * sizeof(__u64);
		double start = now();
		if (ioctl(fd, ONEPROJECT_SET_RECIPE_V5, &cfg)) {
			perror("ONEPROJECT_SET_RECIPE_V5");
			close(fd);
			return 1;
		}
		void *ptr = mmap(NULL, bytes, PROT_READ, MAP_SHARED, fd, 0);
		if (ptr == MAP_FAILED) {
			perror("mmap");
			close(fd);
			return 1;
		}
		const volatile __u64 *p = ptr;
		double init = now() - start;
		__u64 seed = 0x9e3779b97f4a7c15ULL, expected = 0;
		for (unsigned i = 0; i < 200000; i++)
			expected += op_compute(&cfg.recipe, index_at(i, cfg.recipe.count,
								 pattern, &seed), cfg.rounds);
		for (unsigned pass = 0; pass < 2; pass++) {
			__u64 sum = 0;
			seed = 0x9e3779b97f4a7c15ULL;
			start = now();
			for (unsigned i = 0; i < 200000; i++)
				sum += p[index_at(i, cfg.recipe.count, pattern, &seed)];
			double elapsed = now() - start;
			if (sum != expected) {
				fprintf(stderr, "incorrect checksum\n");
				munmap(ptr, bytes);
				close(fd);
				return 1;
			}
			printf("kernel-v5 %s rounds=%u %s init=%.3f ms access=%.3f ms checksum=%" PRIu64 "\n",
				labels[pattern], cfg.rounds, pass ? "warm" : "cold",
				init * 1000, elapsed * 1000, (uint64_t)sum);
		}
		munmap(ptr, bytes);
	}
	close(fd);
	return 0;
}
