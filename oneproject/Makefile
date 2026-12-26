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
	$(BUILD)/cache_test
module:
	$(MAKE) -C "$(KDIR)" M="$(CURDIR)/kernel" modules
integration: $(BUILD)/memory_test
	$(BUILD)/memory_test
clean:
	rm -rf $(BUILD)
	if [ -d "$(KDIR)" ]; then $(MAKE) -C "$(KDIR)" M="$(CURDIR)/kernel" clean; fi

.PHONY: bench bench-kernel
$(BUILD)/cache_test: tests/cache_test.c runtime/cache.c runtime/cache.h include/recipe.h | $(BUILD)
	$(CC) $(CFLAGS) -o $@ tests/cache_test.c runtime/cache.c
$(BUILD)/memory_bench: bench/memory_bench.c runtime/cache.c runtime/cache.h include/recipe.h | $(BUILD)
	$(CC) $(CFLAGS) -o $@ bench/memory_bench.c runtime/cache.c

test: $(BUILD)/cache_test $(BUILD)/memory_bench
BENCH_COUNT ?= 16777216
BENCH_READS ?= 200000
BENCH_TILES ?= 256
BENCH_PATTERN ?= random
BENCH_ROUNDS ?= 0
bench: $(BUILD)/memory_bench
	@set -e; for mode in eager cache direct; do \
		$(BUILD)/memory_bench $$mode $(BENCH_COUNT) $(BENCH_READS) $(BENCH_TILES) $(BENCH_PATTERN) $(BENCH_ROUNDS); \
	done
bench-kernel: $(BUILD)/memory_bench
	$(BUILD)/memory_bench kernel $(BENCH_COUNT) $(BENCH_READS) $(BENCH_TILES) $(BENCH_PATTERN) $(BENCH_ROUNDS)
