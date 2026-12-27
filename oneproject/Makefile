# SPDX-License-Identifier: GPL-2.0-only
CC ?= cc
CFLAGS ?= -O2 -Wall -Wextra -Werror -std=c11
KDIR ?= /lib/modules/$(shell uname -r)/build
# Match the configured kernel compiler, including CachyOS Clang/LTO builds.
# Explicit LLVM= or CC= overrides remain available.
ifeq ($(origin LLVM),undefined)
ifeq ($(origin CC),default)
ifneq ($(shell grep -sl '^CONFIG_CC_IS_CLANG=y$$' "$(KDIR)/include/config/auto.conf" "$(KDIR)/.config" 2>/dev/null),)
KBUILD_TOOLCHAIN := LLVM=1
endif
endif
endif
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
	$(BUILD)/adaptive_v5_test
	$(BUILD)/adaptive_v5_extra_test
	$(BUILD)/kernel_v5_test --oracle-only
	$(BUILD)/adaptive_v5_alloc_test
	$(BUILD)/id24_native_eval_test
module:
	$(MAKE) -C "$(KDIR)" M="$(CURDIR)/kernel" $(KBUILD_TOOLCHAIN) modules
integration: $(BUILD)/memory_test
	$(BUILD)/memory_test
clean:
	rm -rf $(BUILD)
	if [ -d "$(KDIR)" ]; then $(MAKE) -C "$(KDIR)" M="$(CURDIR)/kernel" $(KBUILD_TOOLCHAIN) clean; fi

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

# v0.5 leaves historical userspace sources and benchmark workloads unchanged.
$(BUILD)/memory_bench_v5: bench/memory_bench.c runtime/cache.c runtime/cache.h runtime/adaptive_v5.c runtime/adaptive.h include/recipe.h include/recipe_v5.h | $(BUILD)
	$(CC) $(CFLAGS) -o $@ bench/memory_bench.c runtime/cache.c runtime/adaptive_v5.c
$(BUILD)/adaptive_v5_test: tests/adaptive_test.c runtime/adaptive_v5.c runtime/adaptive.h runtime/cache.h include/recipe.h include/recipe_v5.h | $(BUILD)
	$(CC) $(CFLAGS) -o $@ tests/adaptive_test.c runtime/adaptive_v5.c
$(BUILD)/adaptive_v5_extra_test: tests/adaptive_v4_test.c runtime/adaptive_v5.c runtime/adaptive.h runtime/cache.h include/recipe.h include/recipe_v5.h | $(BUILD)
	$(CC) $(CFLAGS) -o $@ tests/adaptive_v4_test.c runtime/adaptive_v5.c
$(BUILD)/kernel_v5_test: tests/kernel_v5_test.c include/recipe.h include/recipe_v5.h runtime/cache.h | $(BUILD)
	$(CC) $(CFLAGS) -pthread -o $@ $<
test: $(BUILD)/adaptive_v5_test $(BUILD)/adaptive_v5_extra_test $(BUILD)/kernel_v5_test
.PHONY: bench-v5 integration-v5
bench-v5: $(BUILD)/memory_bench $(BUILD)/memory_bench_v4 $(BUILD)/memory_bench_v5
	python3 bench/compare_v5.py $(BUILD) $(BENCH_TRIALS)
integration-v5: $(BUILD)/kernel_v5_test
	$(BUILD)/kernel_v5_test
$(BUILD)/adaptive_v5_alloc_test: tests/adaptive_v5_alloc_test.c runtime/adaptive_v5.c runtime/adaptive.h runtime/cache.h include/recipe.h include/recipe_v5.h | $(BUILD)
	$(CC) $(CFLAGS) -o $@ tests/adaptive_v5_alloc_test.c runtime/adaptive_v5.c -Wl,--wrap=malloc,--wrap=calloc,--wrap=free
test: $(BUILD)/adaptive_v5_alloc_test
$(BUILD)/kernel_v5_bench: bench/kernel_v5_bench.c include/recipe.h include/recipe_v5.h runtime/cache.h | $(BUILD)
	$(CC) $(CFLAGS) -o $@ $<
.PHONY: bench-kernel-v5
bench-kernel-v5: $(BUILD)/kernel_v5_bench
	$(BUILD)/kernel_v5_bench

$(BUILD)/kernel_v53_bench: bench/kernel_v53_bench.c include/recipe.h include/recipe_v5.h runtime/cache.h | $(BUILD)
	$(CC) $(CFLAGS) -o $@ $<

$(BUILD)/kernel_debug_stress: tests/kernel_debug_stress.c include/recipe.h include/recipe_v5.h runtime/cache.h | $(BUILD)
	$(CC) $(CFLAGS) -o $@ $<

.PHONY: test-id24-codec
$(BUILD)/id24_codec_test: tests/id24_codec_test.c include/id24_codec.h | $(BUILD)
	$(CC) $(CFLAGS) -o $@ $< -ldl
test-id24-codec: $(BUILD)/id24_codec_test
	$(BUILD)/id24_codec_test

$(BUILD)/id24_native_test: tests/id24_native_test.c | $(BUILD)
	$(CC) $(CFLAGS) -o $@ $<

$(BUILD)/id24_recipe_test: tests/id24_recipe_test.c include/id24_native.h include/recipe_v5.h include/recipe.h runtime/cache.h | $(BUILD)
	$(CC) $(CFLAGS) -o $@ $<

$(BUILD)/libid24_sysbench.so: bench/id24_sysbench.c include/id24_native.h include/recipe_v5.h include/recipe.h runtime/cache.h | $(BUILD)
	$(CC) $(CFLAGS) -fPIC -shared -o $@ $<

$(BUILD)/id24_native_eval_test: tests/id24_native_eval_test.c include/id24_native_eval.h include/id24_native.h include/recipe_v5.h include/recipe.h runtime/cache.h | $(BUILD)
	$(CC) $(CFLAGS) -o $@ $<
test: $(BUILD)/id24_native_eval_test

# x86 scalar-only arithmetic comparison: no SIMD/FPU registers, no syscall
# or VM overhead. This measures the evaluator, not the running kernel.
.PHONY: bench-native-eval
bench-native-eval: | $(BUILD)
	$(CC) $(CFLAGS) -mgeneral-regs-only -o $(BUILD)/id24_native_eval_scalar tests/id24_native_eval_test.c
	$(BUILD)/id24_native_eval_scalar --bench
