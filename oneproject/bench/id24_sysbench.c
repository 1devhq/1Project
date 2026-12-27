// SPDX-License-Identifier: GPL-2.0-only
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#include "../include/id24_native.h"
#include "../runtime/cache.h"

struct id24_bench_result {
	double init_ms, read_ms, cleanup_ms;
};

static double now_ms(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 1000.0 + t.tv_nsec / 1e6;
}

static uint64_t index_at(unsigned i, uint64_t count, unsigned random, uint64_t *seed)
{
	if (!random)
		return i;
	*seed ^= *seed << 13;
	*seed ^= *seed >> 7;
	*seed ^= *seed << 17;
	return *seed % count;
}

uint64_t id24_bench_expected(uint64_t count, unsigned rounds, unsigned reads,
			    unsigned random)
{
	struct oneproject_recipe r = {count, 123, 37};
	uint64_t seed = UINT64_C(0x9e3779b97f4a7c15), sum = 0;
	for (unsigned i = 0; i < reads; i++)
		sum += op_compute(&r, index_at(i, count, random, &seed), rounds);
	return sum;
}

/* mode: 0 conventional eager RAM, 1 built-in kernel recipe, 2 direct compute. */
int id24_bench_event(unsigned mode, uint64_t count, unsigned rounds,
		    unsigned reads, unsigned random, uint64_t expected,
		    struct id24_bench_result *out)
{
	struct oneproject_recipe_v5 cfg = {{count, 123, 37}, rounds, 0};
	uint64_t seed = UINT64_C(0x9e3779b97f4a7c15), sum = 0;
	int fd = -1, control = -1, rc = 0;
	void *p = MAP_FAILED;
	double start, read_start = 0, end = 0;
	size_t bytes;

	if (!count || count > ONEPROJECT_MAX_BYTES/8 || !reads ||
	    (!random && reads > count) || rounds > ONEPROJECT_V5_MAX_ROUNDS || mode > 2)
		return -EINVAL;
	bytes = count * 8;
	start = now_ms();
	if (mode == 0) {
		p = mmap(NULL, bytes, PROT_READ | PROT_WRITE,
			 MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
		if (p == MAP_FAILED)
			return -errno;
		oneproject_fill_v5(&cfg.recipe, 0, p, count, rounds);
	} else if (mode == 1) {
		control = open(ONEPROJECT_NATIVE_DEVICE, O_RDONLY | O_CLOEXEC);
		if (control < 0)
			return -errno;
		fd = ioctl(control, ONEPROJECT_CREATE_RECIPE_FD, &cfg);
		if (fd < 0) {
			rc = -errno;
			goto cleanup_error;
		}
		p = mmap(NULL, bytes, PROT_READ, MAP_SHARED, fd, 0);
		if (p == MAP_FAILED) {
			rc = -errno;
			goto cleanup_error;
		}
		if (random && madvise(p, bytes, MADV_RANDOM)) {
			rc = -errno;
			goto cleanup_error;
		}
	}

	read_start = now_ms();
	if (mode == 2) {
		for (unsigned i = 0; i < reads; i++)
			sum += op_compute(&cfg.recipe, index_at(i, count, random, &seed), rounds);
	} else {
		const volatile __u64 *values = p;
		for (unsigned i = 0; i < reads; i++)
			sum += values[index_at(i, count, random, &seed)];
	}
	end = now_ms();
	if (sum != expected)
		rc = -EILSEQ;
cleanup_error:
	if (p != MAP_FAILED && munmap(p, bytes) && !rc)
		rc = -errno;
	if (fd >= 0 && close(fd) && !rc)
		rc = -errno;
	if (control >= 0 && close(control) && !rc)
		rc = -errno;
	if (rc)
		return rc;
	out->init_ms = read_start - start;
	out->read_ms = end - read_start;
	out->cleanup_ms = now_ms() - end;
	return 0;
}
