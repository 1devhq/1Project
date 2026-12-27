// SPDX-License-Identifier: GPL-2.0-only
#ifndef ONEPROJECT_ID24_NATIVE_H
#define ONEPROJECT_ID24_NATIVE_H

#include "recipe_v5.h"

/* Returns a new close-on-exec, immutable recipe file descriptor.
 * Use ordinary read(), mmap(PROT_READ, MAP_SHARED), and posix_fadvise().
 */
#define ONEPROJECT_CREATE_RECIPE_FD _IOW('O', 0x03, struct oneproject_recipe_v5)
#define ONEPROJECT_NATIVE_DEVICE "/dev/id24-native"

#endif
