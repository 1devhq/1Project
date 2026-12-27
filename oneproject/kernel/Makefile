# SPDX-License-Identifier: GPL-2.0-only
ifneq ($(KBUILD_EXTMOD),)
obj-m += oneproject_memory.o
else
obj-$(CONFIG_ONEPROJECT_ID24) += oneproject_memory.o
obj-$(CONFIG_ONEPROJECT_ID24_NATIVE) += id24_native.o
endif
