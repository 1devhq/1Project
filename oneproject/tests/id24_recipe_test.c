// SPDX-License-Identifier: GPL-2.0-only
#define _GNU_SOURCE
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/uio.h>
#include <sys/wait.h>
#include <unistd.h>
#include "../include/id24_native.h"
#include "../runtime/cache.h"

static size_t resident(void *p, size_t bytes, size_t page)
{
	size_t pages = bytes / page, n = 0;
	unsigned char *vec = calloc(pages, 1);
	assert(vec && mincore(p, bytes, vec) == 0);
	for (size_t i = 0; i < pages; i++)
		n += vec[i] & 1;
	free(vec);
	return n;
}

static int make_recipe(int control, struct oneproject_recipe_v5 *cfg)
{
	int fd = ioctl(control, ONEPROJECT_CREATE_RECIPE_FD, cfg);
	assert(fd >= 0);
	assert(fcntl(fd, F_GETFD) & FD_CLOEXEC);
	return fd;
}

int main(void)
{
	setvbuf(stdout, NULL, _IONBF, 0);
	const size_t ps = (size_t)sysconf(_SC_PAGESIZE), pp = ps / 8;
	const size_t bytes = 128U << 20;
	assert(ps && bytes % ps == 0);
	int control = open(ONEPROJECT_NATIVE_DEVICE, O_RDONLY | O_CLOEXEC);
	assert(control >= 0);
	struct oneproject_recipe_v5 cfg = {{bytes / 8 - 3, ~0ULL - 19, 37}, 16, 0};
	struct oneproject_recipe_v5 bad = cfg;
	bad.rounds = 65;
	assert(ioctl(control, ONEPROJECT_CREATE_RECIPE_FD, &bad) == -1 && errno == EINVAL);
	int fd = make_recipe(control, &cfg);
	struct stat st;
	assert(fstat(fd, &st) == 0 && st.st_size == (off_t)cfg.recipe.count * 8);
	assert(mmap(NULL, ps, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0) == MAP_FAILED);
	assert(mmap(NULL, ps, PROT_READ | PROT_EXEC, MAP_SHARED, fd, 0) == MAP_FAILED);
	assert(mmap(NULL, ps, PROT_READ, MAP_PRIVATE, fd, 0) == MAP_FAILED);
	assert(mmap(NULL, ps, PROT_READ, MAP_SHARED, fd, bytes) == MAP_FAILED);
	__u64 *p = mmap(NULL, bytes, PROT_READ, MAP_SHARED, fd, 0);
	assert(p != MAP_FAILED);
	assert(mprotect(p, ps, PROT_READ | PROT_WRITE) == -1);
	assert(madvise(p, bytes, MADV_RANDOM) == 0);
	size_t initial = resident(p, bytes, ps);
	assert(initial == 0);
	/* Batch and ordinary short reads must preserve zero residency. */
	__u64 gather[5] = {0, 17, cfg.recipe.count - 1, 17, 2033};
	__u64 expected[5];
	for (size_t i = 0; i < 5; i++)
		expected[i] = op_compute(&cfg.recipe, gather[i], cfg.rounds);
	struct oneproject_gather request = {(uintptr_t)gather, 5, 0};
	assert(ioctl(fd, ONEPROJECT_GATHER_RECIPE, &request) == 0);
	assert(memcmp(gather, expected, sizeof(gather)) == 0);
	gather[0] = 19; gather[1] = cfg.recipe.count;
	assert(ioctl(fd, ONEPROJECT_GATHER_RECIPE, &request) == -1 && errno == ERANGE);
	assert(gather[0] == 19 && gather[1] == cfg.recipe.count);
	request.count = ONEPROJECT_GATHER_MAX + 1;
	assert(ioctl(fd, ONEPROJECT_GATHER_RECIPE, &request) == -1 && errno == EINVAL);
	request.count = 1; request.values = 0;
	assert(ioctl(fd, ONEPROJECT_GATHER_RECIPE, &request) == -1 && errno == EFAULT);
	/* Readable but unwritable output and inaccessible input are rejected. */
	__u64 *userpage = mmap(NULL, ps, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	assert(userpage != MAP_FAILED);
	userpage[0] = 11;
	request.values = (uintptr_t)userpage;
	assert(mprotect(userpage, ps, PROT_READ) == 0);
	assert(ioctl(fd, ONEPROJECT_GATHER_RECIPE, &request) == -1 && errno == EFAULT);
	assert(userpage[0] == 11);
	assert(mprotect(userpage, ps, PROT_NONE) == 0);
	assert(ioctl(fd, ONEPROJECT_GATHER_RECIPE, &request) == -1 && errno == EFAULT);
	assert(munmap(userpage, ps) == 0);
	__u64 words[65]; unsigned char buffer[512];
	assert(oneproject_fill_v5(&cfg.recipe, 511, words, 65, cfg.rounds) == 65);
	assert(pread(fd, buffer, sizeof(buffer), 511*8+3) == sizeof(buffer));
	assert(memcmp(buffer, (unsigned char *)words+3, sizeof(buffer)) == 0);
	struct iovec iov[2] = {{buffer, 7}, {buffer+7, 13}};
	assert(preadv(fd, iov, 2, 511*8+3) == 20);
	assert(memcmp(buffer, (unsigned char *)words+3, 20) == 0);
	assert(pread(fd, buffer, sizeof(buffer), st.st_size-3) == 3);
	__u64 tail = op_compute(&cfg.recipe, cfg.recipe.count-1, cfg.rounds);
	assert(memcmp(buffer, (unsigned char *)&tail+5, 3) == 0);
	assert(pread(fd, buffer, sizeof(buffer), st.st_size) == 0);
	assert(lseek(fd, 511*8+3, SEEK_SET) == 511*8+3);
	assert(read(fd, buffer, 20) == 20);
	assert(memcmp(buffer, (unsigned char *)words+3, 20) == 0);
	assert(lseek(fd, 0, SEEK_CUR) == 511*8+23);
	assert(resident(p, bytes, ps) == 0);
	puts("batch gather and ordinary short reads: PASS (zero pages, unaligned, vectored, EOF, bounds)");
	const size_t indices[] = {0, pp*17+3, pp*1027+17, bytes/8-4};
	for (size_t i = 0; i < sizeof(indices)/sizeof(indices[0]); i++)
		assert(p[indices[i]] == op_compute(&cfg.recipe, indices[i], cfg.rounds));
	assert(p[bytes/8-1] == 0);
	size_t touched = resident(p, bytes, ps);
	assert(touched >= 4 && touched <= 64);
	printf("recipe-only mapping: logical=%zu initial_pages=%zu touched_pages=%zu\n", bytes, initial, touched);
	assert(munmap(p, bytes) == 0);
	assert(posix_fadvise(fd, 0, 0, POSIX_FADV_DONTNEED) == 0);
	p = mmap(NULL, bytes, PROT_READ, MAP_SHARED, fd, 0);
	assert(p != MAP_FAILED);
	size_t after_discard = resident(p, bytes, ps);
	printf("full cache discard: remaining_pages=%zu\n", after_discard);
	assert(after_discard == 0);
	assert(madvise(p, bytes, MADV_RANDOM) == 0);
	/* Explicit clean cache discard and reconstruction from the recipe. */
	assert(p[indices[2]] == op_compute(&cfg.recipe, indices[2], cfg.rounds));
	assert(resident(p, bytes, ps) >= 1);
	__u64 v;
	assert(pread(fd, &v, sizeof(v), ps) == sizeof(v));
	assert(v == op_compute(&cfg.recipe, pp, cfg.rounds));
	assert(((volatile __u64 *)p)[pp] == v); /* populate before range discard */

	/* A range discard must not evict an unrelated cached page. */
	assert(munmap(p, bytes) == 0);
	assert(posix_fadvise(fd, ps, ps, POSIX_FADV_DONTNEED) == 0);
	p = mmap(NULL, bytes, PROT_READ, MAP_SHARED, fd, 0);
	assert(p != MAP_FAILED);
	assert(resident(p + pp, ps, ps) == 0);
	assert(resident(p + pp * 1027, ps, ps) == 1);
	assert(p[pp] == op_compute(&cfg.recipe, pp, cfg.rounds));
	puts("range cache discard: PASS (requested page evicted, unrelated page retained)");

	/* Independent recipe objects never share the singleton inode. */
	struct oneproject_recipe_v5 other = {{pp, 91, 3}, 0, 0};
	int second = make_recipe(control, &other);
	assert(pread(second, &v, sizeof(v), 0) == sizeof(v) && v == 91);
	assert(close(second) == 0 && close(control) == 0);
	pid_t pid = fork();
	assert(pid >= 0);
	if (!pid) {
		__u64 value = 23;
		struct oneproject_gather req = {(uintptr_t)&value, 1, 0};
		assert(ioctl(fd, ONEPROJECT_GATHER_RECIPE, &req) == 0);
		assert(value == op_compute(&cfg.recipe, 23, cfg.rounds));
		assert(pread(fd, &value, 8, 24*8) == 8);
		assert(value == op_compute(&cfg.recipe, 24, cfg.rounds));
		assert(close(fd) == 0);
		assert(p[pp*11] == op_compute(&cfg.recipe, pp*11, cfg.rounds));
		assert(munmap(p, bytes) == 0);
		_exit(0);
	}
	assert(close(fd) == 0);
	int status;
	assert(waitpid(pid, &status, 0) == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0);
	assert(p[0] == op_compute(&cfg.recipe, 0, cfg.rounds));
	assert(munmap(p, bytes) == 0);
	puts("ID24 native recipe: PASS (cold allocation, sparse reads, reclaim/regenerate, read, isolation, fork and permissions)");
	return 0;
}
