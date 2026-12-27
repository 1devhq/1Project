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
	$(BUILD)/adaptive_test
	$(BUILD)/adaptive_v4_test
	$(BUILD)/adaptive_v4_extra_test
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
$(BUILD)/memory_bench: bench/memory_bench.c runtime/cache.c runtime/cache.h runtime/adaptive.c runtime/adaptive.h include/recipe.h | $(BUILD)
	$(CC) $(CFLAGS) -o $@ bench/memory_bench.c runtime/cache.c runtime/adaptive.c

test: $(BUILD)/cache_test $(BUILD)/memory_bench
BENCH_COUNT ?= 16777216
BENCH_READS ?= 200000
BENCH_TILES ?= 256
BENCH_PATTERN ?= random
BENCH_ROUNDS ?= 0
bench: $(BUILD)/memory_bench
	@set -e; for mode in eager cache direct adaptive; do \
		$(BUILD)/memory_bench $$mode $(BENCH_COUNT) $(BENCH_READS) $(BENCH_TILES) $(BENCH_PATTERN) $(BENCH_ROUNDS); \
	done
bench-kernel: $(BUILD)/memory_bench
	$(BUILD)/memory_bench kernel $(BENCH_COUNT) $(BENCH_READS) $(BENCH_TILES) $(BENCH_PATTERN) $(BENCH_ROUNDS)

$(BUILD)/adaptive_test: tests/adaptive_test.c runtime/adaptive.c runtime/adaptive.h runtime/cache.h include/recipe.h | $(BUILD)
	$(CC) $(CFLAGS) -o $@ tests/adaptive_test.c runtime/adaptive.c
test: $(BUILD)/adaptive_test

# Reproducible, fresh-process comparisons (each line independently checked).
.PHONY: bench-matrix
BENCH_TRIALS ?= 3
bench-matrix: $(BUILD)/memory_bench
	@set -e; for trial in $$(seq $(BENCH_TRIALS)); do \
		for pattern in hot random phased sequential; do \
			for mode in eager cache direct adaptive; do \
				$(BUILD)/memory_bench $$mode 1048576 200000 256 $$pattern 16; \
			done; \
		done; \
		for mode in eager cache direct adaptive; do \
			$(BUILD)/memory_bench $$mode 16777216 200000 256 random 0; \
		done; \
	done

# v0.4 is a separate userspace engine; retain v0.2/v0.3 binaries unchanged.
$(BUILD)/memory_bench_v4: bench/memory_bench.c runtime/cache.c runtime/cache.h runtime/adaptive_v4.c runtime/adaptive.h include/recipe.h | $(BUILD)
	$(CC) $(CFLAGS) -o $@ bench/memory_bench.c runtime/cache.c runtime/adaptive_v4.c
$(BUILD)/adaptive_v4_test: tests/adaptive_test.c runtime/adaptive_v4.c runtime/adaptive.h runtime/cache.h include/recipe.h | $(BUILD)
	$(CC) $(CFLAGS) -o $@ tests/adaptive_test.c runtime/adaptive_v4.c
$(BUILD)/adaptive_v4_extra_test: tests/adaptive_v4_test.c runtime/adaptive_v4.c runtime/adaptive.h runtime/cache.h include/recipe.h | $(BUILD)
	$(CC) $(CFLAGS) -o $@ tests/adaptive_v4_test.c runtime/adaptive_v4.c
test: $(BUILD)/adaptive_v4_test $(BUILD)/adaptive_v4_extra_test
.PHONY: bench-v4
bench-v4: $(BUILD)/memory_bench $(BUILD)/memory_bench_v4
	python3 bench/compare_v4.py $(BUILD) $(BENCH_TRIALS)
