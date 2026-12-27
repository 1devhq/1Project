// SPDX-License-Identifier: GPL-2.0-only
#define _GNU_SOURCE
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <unistd.h>

/* No ID24 device, ioctl, library or custom mmap ABI. Normal anonymous RAM. */
static uint64_t expected(unsigned int kind, size_t i, size_t pp)
{
	uint64_t x;

	switch (kind) {
	case 0:
		return UINT64_MAX - 317 + 73 * (uint64_t)i;
	case 1:
		/* Periodic, non-affine, easily LZ4-compressible. */
		return (i % pp) % 5 == 0 ? UINT64_C(0xfedcba9876543210) : i % 7;
	default:
		/* Deterministic high-entropy words, deliberately not an affine series. */
		x = i + UINT64_C(0x9e3779b97f4a7c15);
		x = (x ^ (x >> 30)) * UINT64_C(0xbf58476d1ce4e5b9);
		x = (x ^ (x >> 27)) * UINT64_C(0x94d049bb133111eb);
		return x ^ (x >> 31);
	}
}

int main(int argc, char **argv)
{
	assert(argc == 2);
	unsigned int kind = (unsigned int)strtoul(argv[1], NULL, 10);
	assert(kind <= 2);
	long page_size = sysconf(_SC_PAGESIZE);
	assert(page_size > 0);
	size_t pp = (size_t)page_size / sizeof(uint64_t);
	size_t bytes = 32U << 20, count = bytes / sizeof(uint64_t);
	volatile uint64_t *p = mmap(NULL, bytes, PROT_READ | PROT_WRITE,
				   MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	assert(p != MAP_FAILED);
	assert(madvise((void *)p, bytes, MADV_NOHUGEPAGE) == 0 || errno == EINVAL);
	for (size_t i = 0; i < count; i++)
		p[i] = expected(kind, i, pp);
	assert(madvise((void *)p, bytes, MADV_COLD) == 0);
	assert(madvise((void *)p, bytes, MADV_PAGEOUT) == 0);
	usleep(500000);
	/* Verify every byte, not merely a checksum or sample. */
	for (size_t i = 0; i < count; i++)
		assert(p[i] == expected(kind, i, pp));
	assert(munmap((void *)p, bytes) == 0);
	printf("anonymous pageout and exact readback kind=%u PASS (%zu bytes)\n",
	       kind, bytes);
	return 0;
}
