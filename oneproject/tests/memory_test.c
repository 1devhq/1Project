// SPDX-License-Identifier: GPL-2.0-only
#define _GNU_SOURCE
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>
#include "../include/recipe.h"

int main(void)
{
	long page_size = sysconf(_SC_PAGESIZE);
	struct oneproject_recipe r = { .count = 0, .base = 7, .stride = 13 };
	struct oneproject_recipe replacement;
	__u64 *p, *q;
	size_t length;
	pid_t child;
	int fd, status;

	assert(page_size > 0);
	length = (size_t)page_size * 2;
	r.count = length / sizeof(__u64) - 1;
	fd = open("/dev/oneproject-memory", O_RDWR | O_CLOEXEC);
	if (fd < 0) {
		perror("open /dev/oneproject-memory");
		return 1;
	}
	assert(ioctl(fd, ONEPROJECT_SET_RECIPE, &r) == 0);
	p = mmap(NULL, length, PROT_READ, MAP_SHARED, fd, 0);
	assert(p != MAP_FAILED);
	assert(p[0] == 7 && p[r.count - 1] == oneproject_value(&r, r.count - 1));
	assert(p[r.count] == 0); /* final-page padding */
	assert(mprotect(p, length, PROT_READ | PROT_WRITE) == -1);
	assert(mmap(NULL, length, PROT_READ | PROT_EXEC, MAP_SHARED, fd, 0) == MAP_FAILED);
	assert(mmap(NULL, length, PROT_READ, MAP_SHARED, fd, page_size) == MAP_FAILED);
	replacement = r;
	replacement.base = 999;
	assert(ioctl(fd, ONEPROJECT_SET_RECIPE, &replacement) == 0);
	q = mmap(NULL, page_size, PROT_READ, MAP_SHARED, fd, page_size);
	assert(q != MAP_FAILED);
	assert(q[0] == oneproject_value(&replacement, page_size / sizeof(__u64)));
	assert(p[0] == 7);
	assert(close(fd) == 0);
	child = fork();
	assert(child >= 0);
	if (!child)
		_exit(p[r.count - 1] == oneproject_value(&r, r.count - 1) ? 0 : 1);
	assert(waitpid(child, &status, 0) == child);
	assert(WIFEXITED(status) && WEXITSTATUS(status) == 0);
	assert(munmap(p, length) == 0);
	assert(munmap(q, page_size) == 0);
	puts("memory: PASS (faults, offsets, immutable snapshots, padding, protection, fork)");
	return 0;
}
