// SPDX-License-Identifier: GPL-2.0-only
#define _GNU_SOURCE
#include <assert.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>
#include "../include/recipe_v5.h"
#include "../runtime/cache.h"

static uint64_t next(uint64_t *s)
{
	*s = *s * UINT64_C(6364136223846793005) + 1;
	return *s;
}

int main(int argc, char **argv)
{
	assert(argc == 2);
	uint64_t seed = strtoull(argv[1], NULL, 10);
	long page_size = sysconf(_SC_PAGESIZE);
	assert(page_size > 0);
	size_t ps = (size_t)page_size, pp = ps / sizeof(__u64);
	/* At most 16 MiB per process; independent mappings don't contend
	 * with the existing test's deliberate 1 GiB reservation gate. */
	for (unsigned iter = 0; iter < 4; iter++) {
		size_t pages = (8U << 20) / ps + next(&seed) % ((8U << 20) / ps);
		size_t offset = 1 + next(&seed) % 7;
		size_t length = pages * ps;
		unsigned rounds = (unsigned[]){0, 16, 64, 0}[iter];
		struct oneproject_recipe_v5 cfg = {
			{(offset + pages)*pp - 3, next(&seed), next(&seed)}, rounds, 0
		};
		int fd = open("/dev/oneproject-memory", O_RDWR | O_CLOEXEC);
		assert(fd >= 0 && ioctl(fd, ONEPROJECT_SET_RECIPE_V5, &cfg) == 0);
		volatile __u64 *p = mmap(NULL, length, PROT_READ, MAP_SHARED, fd,
					  (off_t)(offset*ps));
		assert(p != MAP_FAILED && close(fd) == 0);
		/* All pages touched, random start plus reverse traversal. */
		size_t start = next(&seed) % pages;
		for (size_t i = 0; i < pages; i++) {
			size_t page = (start + pages - i) % pages;
			size_t j = page*pp + next(&seed) % (pp-3);
			assert(p[j] == op_compute(&cfg.recipe, offset*pp+j, rounds));
		}
		assert(p[pages*pp-1] == 0);
		size_t middle = pages / 2;
		assert(mprotect((void *)(p+middle*pp), ps, PROT_NONE) == 0);
		assert(mprotect((void *)(p+middle*pp), ps, PROT_READ) == 0);
		pid_t pid = fork();
		assert(pid >= 0);
		if (!pid) {
			assert(p[middle*pp] == op_compute(&cfg.recipe, (offset+middle)*pp, rounds));
			assert(munmap((void *)p, length) == 0);
			_exit(0);
		}
		int status;
		assert(waitpid(pid, &status, 0) == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0);
		assert(munmap((void *)(p+middle*pp), ps) == 0);
		assert(p[(middle+1)*pp] == op_compute(&cfg.recipe, (offset+middle+1)*pp, rounds));
		assert(munmap((void *)p, middle*ps) == 0);
		assert(munmap((void *)(p+(middle+1)*pp), (pages-middle-1)*ps) == 0);
	}
	return 0;
}
