// SPDX-License-Identifier: GPL-2.0-only
#define _GNU_SOURCE
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/wait.h>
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

static void reject_mappings(int fd, size_t ps)
{
	struct oneproject_recipe_v5 cfg = {{ps / 8 * 3, 23, 11}, 16, 0};
	struct oneproject_recipe_v5 invalid = cfg;

	assert(mmap(NULL, ps, PROT_READ, MAP_SHARED, fd, 0) == MAP_FAILED &&
	       errno == EINVAL); /* No recipe has been configured. */
	invalid.recipe.count = 0;
	assert(ioctl(fd, ONEPROJECT_SET_RECIPE_V5, &invalid) == -1 && errno == EINVAL);
	invalid.recipe.count = ONEPROJECT_MAX_BYTES / 8 + 1;
	assert(ioctl(fd, ONEPROJECT_SET_RECIPE_V5, &invalid) == -1 && errno == EINVAL);
	assert(ioctl(fd, ONEPROJECT_SET_RECIPE_V5, NULL) == -1 && errno == EFAULT);
	assert(ioctl(fd, ONEPROJECT_SET_RECIPE_V5, &cfg) == 0);
	assert(mmap(NULL, ps, PROT_READ, MAP_PRIVATE, fd, 0) == MAP_FAILED);
	assert(mmap(NULL, ps, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0) == MAP_FAILED);
	assert(mmap(NULL, ps, PROT_READ | PROT_EXEC, MAP_SHARED, fd, 0) == MAP_FAILED);
	assert(mmap(NULL, ps * 4, PROT_READ, MAP_SHARED, fd, 0) == MAP_FAILED);
	assert(mmap(NULL, ps, PROT_READ, MAP_SHARED, fd, (off_t)ps * 3) == MAP_FAILED);
	__u64 *p = mmap(NULL, ps, PROT_READ, MAP_SHARED, fd, (off_t)ps);
	assert(p != MAP_FAILED);
	assert(p[0] == op_compute(&cfg.recipe, ps / 8, cfg.rounds));
	assert(mprotect(p, ps, PROT_READ | PROT_EXEC) == -1);
	assert(munmap(p, ps) == 0);
	puts("kernel mapping and ioctl rejection: PASS");
}

struct race_args {
	pthread_barrier_t barrier;
	const volatile __u64 *p;
	struct oneproject_recipe_v5 cfg;
	size_t per_page;
};

static void *race_reader(void *arg)
{
	struct race_args *a = arg;
	int ret = pthread_barrier_wait(&a->barrier);

	assert(ret == 0 || ret == PTHREAD_BARRIER_SERIAL_THREAD);
	for (size_t page = 0; page < 32; page++)
		for (size_t j = 0; j < a->per_page; j += 127) {
			size_t index = page * a->per_page + j;
			assert(a->p[index] == op_compute(&a->cfg.recipe, index,
						       a->cfg.rounds));
		}
	return NULL;
}

static void lifecycle_test(size_t ps)
{
	int fd = open("/dev/oneproject-memory", O_RDWR | O_CLOEXEC);
	assert(fd >= 0);
	struct race_args a = {
		.cfg = {{ps / 8 * 34, ~0ULL - 9, 51}, 64, 0},
		.per_page = ps / 8
	};
	pthread_t threads[8];

	assert(ioctl(fd, ONEPROJECT_SET_RECIPE_V5, &a.cfg) == 0);
	a.p = mmap(NULL, ps * 34, PROT_READ, MAP_SHARED, fd, 0);
	assert(a.p != MAP_FAILED);
	assert(close(fd) == 0); /* VMAs must retain backing state independently. */
	assert(pthread_barrier_init(&a.barrier, NULL, 8) == 0);
	for (size_t i = 0; i < 8; i++)
		assert(pthread_create(&threads[i], NULL, race_reader, &a) == 0);
	for (size_t i = 0; i < 8; i++)
		assert(pthread_join(threads[i], NULL) == 0);
	assert(pthread_barrier_destroy(&a.barrier) == 0);

	/* Child faults the last page; parent has not touched that PTE yet. */
	pid_t child = fork();
	assert(child >= 0);
	size_t index = a.per_page * 33;
	if (!child) {
		assert(a.p[index] == op_compute(&a.cfg.recipe, index, a.cfg.rounds));
		assert(munmap((void *)a.p, ps * 34) == 0);
		_exit(0);
	}
	int status;
	assert(waitpid(child, &status, 0) == child);
	assert(WIFEXITED(status) && WEXITSTATUS(status) == 0);
	assert(a.p[index] == op_compute(&a.cfg.recipe, index, a.cfg.rounds));
	/* Split the VMA, release one side, then read the remaining side. */
	assert(munmap((void *)(a.p + a.per_page * 32), ps) == 0);
	assert(munmap((void *)a.p, ps * 32) == 0);
	assert(a.p[index + 1] == op_compute(&a.cfg.recipe, index + 1, a.cfg.rounds));
	assert(munmap((void *)(a.p + index), ps) == 0);
	puts("kernel concurrent faults, fork, close and split lifetime: PASS");
}

/* Sequential speculation must not cross PROT_NONE/split VMA boundaries,
 * the original mmap offset, or the logical tail of the recipe.
 */
static void batch_boundary_test(size_t ps)
{
	const size_t pp = ps / 8, pages = 48, offset = 7;
	struct oneproject_recipe_v5 cfg = {{(offset + pages)*pp - 3,
					    ~0ULL - 11, 37}, 0, 0};
	int fd = open("/dev/oneproject-memory", O_RDWR | O_CLOEXEC);
	assert(fd >= 0);
	for (unsigned rounds = 0; rounds <= 16; rounds += 16) {
		cfg.rounds = rounds;
		assert(ioctl(fd, ONEPROJECT_SET_RECIPE_V5, &cfg) == 0);
		__u64 *p = mmap(NULL, pages*ps, PROT_READ, MAP_SHARED, fd,
				(off_t)(offset*ps));
		assert(p != MAP_FAILED);
		assert(mprotect(p + 9*pp, ps, PROT_NONE) == 0);
		for (size_t i = 0; i < 9*pp; i++)
			assert(p[i] == op_compute(&cfg.recipe, offset*pp+i, rounds));
		assert(mprotect(p + 9*pp, ps, PROT_READ) == 0);
		assert(munmap(p + 23*pp, ps) == 0);
		for (size_t i = 9*pp; i < pages*pp; i++) {
			if (i / pp == 23)
				continue;
			size_t index = offset*pp + i;
			__u64 expected = index < cfg.recipe.count ?
				op_compute(&cfg.recipe, index, rounds) : 0;
			assert(p[i] == expected);
		}
		assert(munmap(p, 23*ps) == 0);
		assert(munmap(p + 24*pp, (pages-24)*ps) == 0);
	}
	assert(close(fd) == 0);
	puts("kernel sequential batch, offsets, VMA boundaries and tail: PASS");
}

/* Hit both sides of the directory leaf boundary and request out of order. */
static void directory_test(size_t ps)
{
	size_t pp = ps / 8, pages = 1030;
	struct oneproject_recipe_v5 cfg = {{pages*pp, 5, 17}, 0, 0};
	int fd = open("/dev/oneproject-memory", O_RDWR | O_CLOEXEC);
	assert(fd >= 0);
	assert(ioctl(fd, ONEPROJECT_SET_RECIPE_V5, &cfg) == 0);
	const volatile __u64 *p = mmap(NULL, pages*ps, PROT_READ, MAP_SHARED, fd, 0);
	assert(p != MAP_FAILED);
	const size_t order[] = {1025, 0, 511, 512, 1023, 1024, 1, 1029, 512};
	for (size_t i = 0; i < sizeof(order)/sizeof(order[0]); i++) {
		size_t idx = order[i]*pp;
		assert(p[idx] == op_compute(&cfg.recipe, idx, 0));
		assert(p[idx+pp-1] == op_compute(&cfg.recipe, idx+pp-1, 0));
	}
	assert(munmap((void *)p, pages*ps) == 0);
	assert(close(fd) == 0);
	puts("kernel sparse directory leaf boundaries: PASS");
}

static void budget_test(size_t ps)
{
	int fd = open("/dev/oneproject-memory", O_RDWR | O_CLOEXEC);
	assert(fd >= 0);
	struct oneproject_recipe_v5 cfg = {{ONEPROJECT_MAX_BYTES / 8, 1, 1}, 0, 0};

	assert(ioctl(fd, ONEPROJECT_SET_RECIPE_V5, &cfg) == 0);
	/* Reserve virtual bytes only. Do not materialize the 1 GiB mapping. */
	void *p = mmap(NULL, ONEPROJECT_MAX_BYTES, PROT_READ, MAP_SHARED, fd, 0);
	assert(p != MAP_FAILED);
	assert(mmap(NULL, ps, PROT_READ, MAP_SHARED, fd, 0) == MAP_FAILED &&
	       errno == ENOMEM);
	assert(munmap(p, ONEPROJECT_MAX_BYTES) == 0);
	p = mmap(NULL, ps, PROT_READ, MAP_SHARED, fd, 0);
	assert(p != MAP_FAILED);
	assert(((volatile __u64 *)p)[0] == 1);
	assert(munmap(p, ps) == 0);
	assert(close(fd) == 0);
	puts("kernel aggregate mapping budget and release: PASS");
}

/* Requires prepopulate=1 prepopulate_fail_after=3, 128 MiB limit.
 * A maximum-size lazy reservation afterward proves mmap failures released
 * all aggregate accounting, rather than just returning ENOMEM repeatedly.
 */
static void prepop_failure_test(void)
{
	long page_size = sysconf(_SC_PAGESIZE);
	assert(page_size > 0);
	size_t ps = (size_t)page_size;
	int fd = open("/dev/oneproject-memory", O_RDWR | O_CLOEXEC);
	struct oneproject_recipe_v5 cfg = {{ONEPROJECT_MAX_BYTES / 8, 5, 17}, 0, 0};

	assert(fd >= 0 && ps > 0);
	assert(ioctl(fd, ONEPROJECT_SET_RECIPE_V5, &cfg) == 0);
	for (int i = 0; i < 16; i++)
		assert(mmap(NULL, ps*8, PROT_READ, MAP_SHARED, fd, 0) == MAP_FAILED &&
		       errno == ENOMEM);
	void *p = mmap(NULL, ONEPROJECT_MAX_BYTES, PROT_READ, MAP_SHARED, fd, 0);
	if (p == MAP_FAILED)
		perror("full lazy reservation after injected prepopulation failures");
	assert(p != MAP_FAILED);
	assert(munmap(p, ONEPROJECT_MAX_BYTES) == 0);
	p = mmap(NULL, ps, PROT_READ, MAP_SHARED, fd, 0);
	assert(p != MAP_FAILED);
	assert(((volatile __u64 *)p)[0] == 5);
	assert(munmap(p, ps) == 0 && close(fd) == 0);
	puts("kernel prepopulation partial failure and reservation rollback: PASS");
}

int main(int argc, char **argv)
{
	if (argc == 2 && !strcmp(argv[1], "--prepop-failure")) {
		prepop_failure_test();
		return 0;
	}
	oracle_test();
	if (argc == 2 && !strcmp(argv[1], "--oracle-only"))
		return 0;
	alarm(120);
	long ps = sysconf(_SC_PAGESIZE);
	assert(ps > 0);
	size_t length = (size_t)ps * 2;
	struct oneproject_recipe_v5 cfg = { { length / 8 - 3, ~0ULL - 7, 17 }, 16, 0 };
	int fd = open("/dev/oneproject-memory", O_RDWR | O_CLOEXEC);
	if (fd < 0) {
		perror("open /dev/oneproject-memory");
		return 1;
	}
	reject_mappings(fd, (size_t)ps);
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
	lifecycle_test((size_t)ps);
	budget_test((size_t)ps);
	batch_boundary_test((size_t)ps);
	directory_test((size_t)ps);
	alarm(0);
	puts("kernel v0.5.3 integration: PASS");
}
