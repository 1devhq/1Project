// SPDX-License-Identifier: GPL-2.0-only
#ifndef ONEPROJECT_ID24_NATIVE_H
#define ONEPROJECT_ID24_NATIVE_H

#include "recipe_v5.h"

/* Returns a new close-on-exec, immutable recipe file descriptor.
 * Use ordinary read(), mmap(PROT_READ, MAP_SHARED), and posix_fadvise().
 */
#define ONEPROJECT_CREATE_RECIPE_FD _IOW('O', 0x03, struct oneproject_recipe_v5)
#define ONEPROJECT_GATHER_MAX 1024U
/* On a recipe fd: replace an array of indices with their exact values.
 * Fixed-width pointer for compat callers. No data pages are materialized.
 * An invalid index returns ERANGE before any output is copied.
 */
struct oneproject_gather {
	__u64 values;
	__u32 count;
	__u32 reserved;
};
#define ONEPROJECT_GATHER_RECIPE _IOW('O', 0x04, struct oneproject_gather)
#define ONEPROJECT_NATIVE_DEVICE "/dev/id24-native"

#endif
