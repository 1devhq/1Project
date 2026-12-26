// SPDX-License-Identifier: GPL-2.0-only
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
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
#include "../runtime/adaptive.h"

static double now(void)
{
	struct timespec t;
	if (clock_gettime(CLOCK_MONOTONIC, &t)) {
		perror("clock_gettime");
		exit(1);
	}
	return t.tv_sec + t.tv_nsec / 1e9;
}

static __u64 number(const char *s, __u64 max)
{
	char *end;
	unsigned long long n;
	errno = 0;
	n = strtoull(s, &end, 10);
	if (*s < '0' || *s > '9' || errno || *end || !n || n > max) {
		fprintf(stderr, "invalid argument: %s\n", s);
		exit(2);
	}
	return n;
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

int main(int argc, char **argv)
{
	struct oneproject_recipe r = {0, 123, 37};
	struct op_cache *cache = NULL;
	struct op_adaptive *adaptive = NULL;
	struct op_adaptive_stats as = {0};
	struct op_cache_stats stats = {0};
	__u64 *dense = NULL, *mapped = MAP_FAILED;
	__u64 requests, slots, i, index, v, sum = 0, expected = 0;
	__u64 seed = 0x9e3779b97f4a7c15ULL;
	double start, initialized, finished;
	unsigned rounds = 0;
	int mode, pattern, fd = -1, result = 1;
	size_t bytes;
	struct rusage usage;

	if (argc != 6 && argc != 7) {
		fprintf(stderr, "usage: %s eager|cache|direct|kernel|adaptive count reads cache_tiles sequential|random|hot|phased [mix_rounds]\n", argv[0]);
		return 2;
	}
	if (!strcmp(argv[1], "eager")) mode = 0;
	else if (!strcmp(argv[1], "cache")) mode = 1;
	else if (!strcmp(argv[1], "direct")) mode = 2;
	else if (!strcmp(argv[1], "kernel")) mode = 3;
	else if (!strcmp(argv[1], "adaptive")) mode = 4;
	else return 2;
	r.count = number(argv[2], ONEPROJECT_MAX_BYTES / sizeof(__u64));
	requests = number(argv[3], 100000000ULL);
	slots = number(argv[4], 131072);
	if (!strcmp(argv[5], "sequential")) pattern = 0;
	else if (!strcmp(argv[5], "random")) pattern = 1;
	else if (!strcmp(argv[5], "hot")) pattern = 2;
	else if (!strcmp(argv[5], "phased")) pattern = 3;
	else return 2;
	if (argc == 7 && strcmp(argv[6], "0"))
		rounds = number(argv[6], OP_MAX_ROUNDS);
	if (mode == 3 && rounds) {
		fprintf(stderr, "kernel supports affine recipes only\n");
		return 2;
	}
	bytes = r.count * sizeof(__u64);
	start = now();
	if (mode == 0) {
		dense = malloc(bytes);
		if (!dense) { perror("malloc"); goto out; }
		if (!rounds)
			oneproject_fill(&r, 0, dense, r.count);
		else
			for (i = 0; i < r.count; i++)
				dense[i] = op_compute(&r, i, rounds);
	} else if (mode == 1) {
		cache = op_cache_create_mixed(&r, slots, rounds);
		if (!cache) { perror("cache"); goto out; }
	} else if (mode == 4) {
		adaptive = op_adaptive_create(&r, slots * 4096, rounds);
		if (!adaptive) { perror("adaptive"); goto out; }
	} else if (mode == 3) {
		fd = open("/dev/oneproject-memory", O_RDWR | O_CLOEXEC);
		if (fd < 0) { perror("device"); goto out; }
		if (ioctl(fd, ONEPROJECT_SET_RECIPE, &r)) { perror("ioctl"); goto out; }
		mapped = mmap(NULL, bytes, PROT_READ, MAP_SHARED, fd, 0);
		if (mapped == MAP_FAILED) { perror("mmap"); goto out; }
	}
	initialized = now();
	for (i = 0; i < requests; i++) {
		index = index_at(i, r.count, pattern, &seed);
		if (mode == 0) v = dense[index];
		else if (mode == 1) {
			if (op_cache_read(cache, index, &v)) goto out;
		} else if (mode == 2) v = op_compute(&r, index, rounds);
		else if (mode == 4) {
			if (op_adaptive_read(adaptive, index, &v)) goto out;
		} else v = mapped[index];
		sum += v;
	}
	finished = now();
	if (getrusage(RUSAGE_SELF, &usage)) { perror("getrusage"); goto out; }
	/* Identical access trace, independently checked outside timed region. */
	seed = 0x9e3779b97f4a7c15ULL;
	for (i = 0; i < requests; i++)
		expected += op_compute(&r, index_at(i, r.count, pattern, &seed), rounds);
	if (sum != expected) {
		fprintf(stderr, "incorrect checksum\n");
		goto out;
	}
	printf("%-6s %-10s rounds=%u logical=%zu B init=%.3f ms access=%.3f ms peak_rss=%ld KiB checksum=%" PRIu64,
		argv[1], argv[5], rounds, bytes, (initialized-start)*1000,
		(finished-initialized)*1000, usage.ru_maxrss, (uint64_t)sum);
	if (cache) {
		op_cache_get_stats(cache, &stats);
		printf(" allocated=%zu B resident_tiles=%zu hits=%llu misses=%llu evictions=%llu generated=%llu",
			stats.allocated_bytes, stats.resident_tiles,
			(unsigned long long)stats.hits, (unsigned long long)stats.misses,
			(unsigned long long)stats.evictions,
			(unsigned long long)stats.generated_values);
	}
	if (adaptive) {
		op_adaptive_get_stats(adaptive, &as);
		printf(" allocated=%zu B budget=%zu B hits=%llu computed=%llu generated=%llu evictions=%llu bypass=%llu transitions=%llu mode=%d",
			as.allocated_bytes, as.budget_bytes, (unsigned long long)as.hits,
			(unsigned long long)as.computed, (unsigned long long)as.generated, (unsigned long long)as.evictions,
			(unsigned long long)as.bypass_reads, (unsigned long long)as.transitions, as.mode);
	}
	puts("");
	result = 0;
out:
	free(dense);
	op_cache_destroy(cache);
	op_adaptive_destroy(adaptive);
	if (mapped != MAP_FAILED) munmap(mapped, bytes);
	if (fd >= 0) close(fd);
	return result;
}
