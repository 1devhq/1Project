/* SPDX-License-Identifier: GPL-2.0-only */
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "../include/id24_native_eval.h"
#include "../runtime/cache.h"

static __u64 seed = 0x6a09e667f3bcc909ULL;
static __u64 random64(void)
{
	seed ^= seed << 13;
	seed ^= seed >> 7;
	seed ^= seed << 17;
	return seed;
}

static void check_slice(const struct oneproject_recipe_v5 *c, __u64 pos, unsigned n)
{
	__u64 buf[ONEPROJECT_SHORT_READ_WORDS+2];
	unsigned off = 99;
	for (unsigned i = 0; i < ONEPROJECT_SHORT_READ_WORDS+2; i++) buf[i] = ~0ULL;
	int actual = oneproject_short_read_v5(c, pos, n, buf+1, &off);
	__u64 size = c->recipe.count * 8;
	unsigned expected = pos >= size ? 0 : (size-pos < n ? (unsigned)(size-pos) : n);
	assert(actual == (int)expected);
	assert(buf[0] == ~0ULL && buf[ONEPROJECT_SHORT_READ_WORDS+1] == ~0ULL);
	if (!expected) return;
	assert(off == pos%8);
	const unsigned char *b = (const unsigned char *)(buf+1)+off;
	for (unsigned i = 0; i < expected;) {
		__u64 v = op_compute(&c->recipe, (pos+i)/8, c->rounds);
		unsigned start = (pos+i)%8, len = 8-start;
		if (len > expected-i) len = expected-i;
		assert(!memcmp(b+i, (unsigned char *)&v+start, len));
		i += len;
	}
}

static void differential(void)
{
	__u64 indices[ONEPROJECT_GATHER_MAX+2], copy[ONEPROJECT_GATHER_MAX+2];
	for (unsigned rounds = 0; rounds <= ONEPROJECT_V5_MAX_ROUNDS; rounds++) {
		for (unsigned trial = 0; trial < 128; trial++) {
			struct oneproject_recipe_v5 c = {{1+(random64()%(ONEPROJECT_MAX_BYTES/8)), random64(), random64()}, rounds, 0};
			if (trial%4 == 0) c.recipe.count = 1+trial;
			if (trial%7 == 0) c.recipe.stride = 0;
			unsigned n = 1+random64()%ONEPROJECT_GATHER_MAX;
			if (trial < 4) n = ONEPROJECT_GATHER_MAX-trial;
			indices[0] = indices[n+1] = ~0ULL;
			for (unsigned i = 1; i <= n; i++) indices[i] = random64()%c.recipe.count;
			memcpy(copy, indices, (n+2)*8);
			assert(oneproject_gather_v5(&c, indices+1, n) == 0);
			assert(indices[0] == ~0ULL && indices[n+1] == ~0ULL);
			for (unsigned i = 1; i <= n; i++) assert(indices[i] == op_compute(&c.recipe, copy[i], rounds));
			/* Late bad index must leave the entire batch untouched. */
			copy[n] = c.recipe.count;
			memcpy(indices, copy, (n+2)*8);
			assert(oneproject_gather_v5(&c, indices+1, n) == -1);
			assert(!memcmp(indices, copy, (n+2)*8));
			check_slice(&c, random64()%(c.recipe.count*8), random64()%513);
			check_slice(&c, c.recipe.count*8-1, 512);
			check_slice(&c, c.recipe.count*8, 512);
			check_slice(&c, ~0ULL, 512);
		}
	}
	struct oneproject_recipe_v5 c = {{130, ~0ULL, ~0ULL}, 16, 0};
	for (unsigned off = 0; off < 8; off++)
		for (unsigned n = 0; n <= 512; n++) {
			check_slice(&c, off, n);
			check_slice(&c, c.recipe.count*8-8+off, n);
		}
	assert(oneproject_gather_v5(&c, indices, 0) == -1);
	assert(oneproject_gather_v5(&c, indices, ONEPROJECT_GATHER_MAX+1) == -1);
	unsigned off = 0;
	assert(oneproject_short_read_v5(&c, 0, 513, indices, &off) == -1);
	c.rounds = 65;
	assert(oneproject_gather_v5(&c, indices, 1) == -1);
	assert(oneproject_short_read_v5(&c, 0, 1, indices, &off) == -1);
	c.rounds = 0; c.recipe.count = ONEPROJECT_MAX_BYTES/8+1;
	assert(oneproject_short_read_v5(&c, 0, 1, indices, &off) == -1);
	puts("native evaluator: PASS (8320 randomized gathers, 41488 byte slices, all 65 round counts, bounds, overflow, zero stride, sentinels)");
}

static uint64_t ns(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (uint64_t)t.tv_sec*1000000000ULL + t.tv_nsec;
}

static void benchmark(void)
{
	__u64 input[ONEPROJECT_GATHER_MAX], values[ONEPROJECT_GATHER_MAX], sums[2];
	for (unsigned rounds = 0; rounds <= 64; rounds += 16) {
		struct oneproject_recipe_v5 c = {{1ULL<<24, 123, 37}, rounds, 0};
		for (unsigned i = 0; i < ONEPROJECT_GATHER_MAX; i++) input[i] = random64()%c.recipe.count;
		uint64_t times[2];
		for (unsigned mode = 0; mode < 2; mode++) {
			sums[mode] = 0;
			uint64_t begin = ns();
			for (unsigned repeat = 0; repeat < 2048; repeat++) {
				memcpy(values, input, sizeof(values));
				if (mode) {
					assert(oneproject_gather_v5(&c, values, ONEPROJECT_GATHER_MAX) == 0);
				} else {
					for (unsigned i = 0; i < ONEPROJECT_GATHER_MAX; i++) {
						assert(values[i] < c.recipe.count);
						oneproject_fill_v5(&c.recipe, values[i], &values[i], 1, rounds);
					}
				}
				for (unsigned i = 0; i < ONEPROJECT_GATHER_MAX; i++) sums[mode] += values[i];
			}
			times[mode] = ns()-begin;
		}
		assert(sums[0] == sums[1]);
		printf("rounds=%u scalar=%llu us interleaved=%llu us speedup=%llu.%02llux checksum=PASS\n", rounds,
		       (unsigned long long)(times[0]/1000), (unsigned long long)(times[1]/1000),
		       (unsigned long long)(times[0]/times[1]),
		       (unsigned long long)((times[0]%times[1])*100/times[1]));
	}
}

int main(int argc, char **argv)
{
	differential();
	if (argc == 2 && !strcmp(argv[1], "--bench")) benchmark();
	return 0;
}
