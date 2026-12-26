# SPDX-License-Identifier: GPL-2.0-only
CC ?= cc
CFLAGS ?= -O2 -Wall -Wextra -Werror -std=c11
KDIR ?= /lib/modules/$(shell uname -r)/build
BUILD := .build
.PHONY: all test module integration clean
all: test
$(BUILD):
	mkdir -p $@
$(BUILD)/recipe_test: tests/recipe_test.c include/recipe.h | $(BUILD)
	$(CC) $(CFLAGS) -o $@ $<
$(BUILD)/memory_test: tests/memory_test.c include/recipe.h | $(BUILD)
	$(CC) $(CFLAGS) -o $@ $<
test: $(BUILD)/recipe_test $(BUILD)/memory_test
	$(BUILD)/recipe_test
module:
	$(MAKE) -C "$(KDIR)" M="$(CURDIR)/kernel" modules
integration: $(BUILD)/memory_test
	$(BUILD)/memory_test
clean:
	rm -rf $(BUILD)
	if [ -d "$(KDIR)" ]; then $(MAKE) -C "$(KDIR)" M="$(CURDIR)/kernel" clean; fi
