# The 1Project — research foundation 0.1

Experimental Linux-based computing architecture. The objective is to rethink
how computation is represented, remembered, scheduled, executed and optimized
without sacrificing Linux compatibility by default.

**Baseline:** upstream Linux v7.4, commit
`87b69755cfd30f028f8f8822a7f1ea88036f7d88`. Research changes live on a
separate branch; upstream history is preserved. This fork is not an upstream
Linux submission. Only a human reviewer may certify a DCO sign-off.

## Research portfolio

| ID | Research program | Initial milestone |
|---|---|---|
| 01 | Intent-Based Computing | Typed, permission-checked capability graph |
| 02 | Computational Inheritance | Content-addressed pure-result cache with versioned dependencies and provenance |
| 03 | Self-Evolving Software | Isolated candidate generation, differential correctness checks, benchmark gate and rollback |
| 04 | Universal Semantic Memory | Explicitly scoped information graph and read-only relationship API |
| 14 | Dependency-Agnostic Execution | Symbolic u64 arithmetic DAG with unresolved operands |
| 15 | Reusable Execution Graphs | Validate and cache immutable graphs with ABI and hardware profiles |
| 18 | Memory Without Addresses | Logical object identities backed by ordinary virtual memory |
| 19 | Autonomous Parallelization | Prove independence for a restricted workload and map its graph to worker cores |
| 24 | Computation-on-Demand Memory | Read-only affine recipe page generation — prototype here |
| 25 | SatenFoid Encoded Heterogeneous Execution | Versioned executable encoding, CPU reference interpreter, then GPU-resident interpreter and fused kernels |

ID24 now has two distinct experimental implementations: the original
opt-in recipe mapping device and the automatic lossless ID24 zswap codec.
The latter is the default compressor for newly configured kernels in this
fork, and handles ordinary application swap pages without a custom ABI.
It does not replace general allocation, address translation or resident
memory access. All other entries remain research work, not implemented
features. SatenFoid's actual encoding format and integration are
future work; no existing SatenFoid compatibility is claimed.

## First experiment: computation-on-demand memory

A logical array of unsigned 64-bit elements is specified by three values:
`count`, `base`, and `stride` (24 bytes). When userspace first accesses an
unpopulated page of its read-only mapping, a kernel fault handler allocates
that page and generates its contents. Arithmetic wraps modulo 2^64.
The file descriptor configures a recipe; each mapping snapshots it.
Pages are not eagerly generated. Existing mappings do not change when the
file is configured again. The last partial page is zero-padded.

This is an actual demand-generated virtual-memory interface; not literal
addressless hardware or a compression scheme for arbitrary inputs.
Touched pages consume RAM and are not automatically reclaimed/recomputed by
this prototype. Page-table and allocation overhead remain. Kernel privilege
is required to access the device by default, and each logical mapping is
bounded to 1 GiB. The code generates only the fixed affine recipe: it cannot
accept executable user instructions in kernel space.

### Build / test

From the Linux tree root:

```sh
make -C oneproject test
```

Builds and runs the arithmetic reference checks; also compiles (but does not
run) the device integration test. A kernel module build needs prepared,
matching Linux kernel headers. In an isolated VM with matching headers:

```sh
make -C oneproject module
sudo insmod oneproject/kernel/oneproject_memory.ko
sudo make -C oneproject integration
sudo rmmod oneproject_memory
```

Use a disposable VM with your normal Secure Boot and module signing policy,
not your everyday boot kernel. If the VM enforces signed modules, sign this
module with the VM's authorized key before loading it. Keep host security
configuration unchanged. Do not load unreviewed experimental kernel code
on a production machine.

## Research architecture and order

1. Start with deterministic memory recipes and immutable graph descriptors.
2. Build an unprivileged CPU execution runtime with a serial oracle,
   explicit alias/dependency rules and a bounded parallel scheduler.
3. Add verified graph/result reuse partitioned by ownership and version.
4. Extend symbolic operations and logical object identities; unsupported
   semantics fall back to ordinary execution.
5. Implement a versioned SatenFoid execution format, with validation,
   differential tests, bounded GPU execution and VRAM residency.
6. Investigate kernel-level scheduling or memory integration only after
   the userspace experiments demonstrate correctness and measurable gains.
7. Add the intent, semantic memory and self-evolution subsystems above the
   validated primitives. Never execute generated code inside the kernel.

No project may claim transparent arbitrary x86-to-GPU execution without
correctness evidence. GPU bandwidth is not latency; benchmark PCIe
transfers, GPU launch overhead, device-resident workloads and CPU baselines
separately. Current CPU/GPU silicon is not modified by this project.

Track correctness, execution time, throughput, CPU use, peak resident
memory, tail latency, and regressions against the identical unmodified
Linux baseline. Require reproducible reports and opt-in experiments.

## Verification at initial commit

- Both userspace executables compiled with warnings treated as errors.
- Arithmetic recipe test passed.
- Kernel module build and live VM integration are **not verified** yet
  (this development environment has no matching kernel build tree).
- The kernel ABI is experimental, not stable.
- AI assistance generated this initial design, source and tests from the
  project discussion. Human review is required before kernel loading.

## Bounded computation cache and benchmark (0.2)

The userspace runtime in `runtime/` implements an immutable logical array
with a bounded, direct-mapped tile cache. A miss generates up to 512 u64
values; collisions discard the old tile and regenerate it if accessed again.
The cache is intentionally single-threaded. The fixed memory budget includes
the tile storage and metadata; allocator overhead is additional. An optional
nonlinear 1–64 round deterministic mixer models expensive recomputation.
This is a synthetic workload, not a cryptographic primitive. The nonlinear
recipe is userspace-only; the kernel module still implements the affine ABI.

Compare dense eager allocation, bounded lazy caching, and direct evaluation
using identical deterministic access traces and validated checksums:

```sh
make -C oneproject test
make -C oneproject bench
make -C oneproject bench BENCH_PATTERN=sequential
make -C oneproject bench BENCH_COUNT=1048576 BENCH_READS=1000000 BENCH_PATTERN=hot BENCH_ROUNDS=16
```

The defaults are a 128 MiB logical array, 200,000 reads, 256 cache tiles,
random access and zero mixing rounds. `hot` restricts access to the first
32,768 values (or fewer if the array is smaller). Each mode runs in a fresh
process; reports include setup time, access time, process peak RSS (KiB on
Linux), checksum, and cache hit/miss/eviction/allocated-byte counts.
RSS includes the executable and allocator and is not a precise measurement
of kernel-owned memory. Use repeated trials on the same machine before
drawing performance conclusions. The benchmark is synthetic, not an
application speedup claim.

For the existing opt-in module, after building and loading it in a disposable
VM as described above, run `sudo make -C oneproject bench-kernel`.
It accepts only `BENCH_ROUNDS=0`. No host module was loaded in these tests.

Initial observations (single trials in the development environment):

- 128 MiB affine random workload: dense data took 131,456 KiB peak RSS;
  bounded caching took 1,408 KiB peak RSS (1,052,768 bytes allocated for
  cache storage and metadata), but accesses were slower. Direct arithmetic
  avoided the unnecessary storage and was fastest in the access phase.
- 8 MiB nonlinear hot-set workload, one million reads, 16 mixing rounds:
  the cache generated 32,768 values, had 999,936 hits and 64 misses,
  and completed accesses in 6.5 ms vs 55.1 ms direct evaluation.
  Eager allocation accessed in 3.2 ms but required 45.5 ms setup.
  These are indicative single runs, not hardware-specific guarantees.

The next step is to choose between direct evaluation and caching based on
measured computation cost and locality, then evaluate more realistic
workloads. The kernel interface has not yet been built or live-tested.

## Adaptive computation-on-demand runtime (0.3)

ID 24 now has a separate adaptive userspace engine
(`runtime/adaptive.{c,h}`). The original v0.2 cache remains unchanged as a
baseline. The adaptive API provides validated scalar reads and range reads.

- **Direct:** affine recipes require only a descriptor; no array/cache is
  allocated. An insufficient cache budget or failed allocation also falls
  back to deterministic evaluation.
- **Dense:** when the complete logical array fits the budget, use indexed
  blocks with a per-element validity bitmap; generate only touched elements.
- **Sparse:** use four-way associative 64-element blocks with LRU replacement
  and per-element validity. A cold read generates one value rather than an
  entire 512-element tile.
- **Bypass:** after a 4096-read window with fewer than 3.125% cache hits,
  compute directly for 16384 reads, then probe the cache again.
- **Hot:** a concentrated, sufficiently reusable sample can materialize a
  contiguous hot window using spare budget. Retire it when fewer than half
  the next 4096 reads hit that window.

The policy is a heuristic based on recipe cost (mixing rounds) and observed
locality, not a guarantee of globally optimal latency. All temporary and
persistent requested allocations are bounded by the caller's budget,
excluding malloc metadata. The hot window reserves spare budget rather than
temporarily exceeding it. Unlike a swap device, immutable recipe values
cannot be modified. The adaptive runtime is single-threaded; independent
instances may run concurrently. The kernel module and affine ABI are
unchanged and not yet live-tested.

```sh
make -C oneproject test
make -C oneproject bench BENCH_COUNT=1048576 BENCH_ROUNDS=16 BENCH_PATTERN=phased
make -C oneproject bench-matrix BENCH_TRIALS=3
```

The benchmark reports the original eager/cache/direct variants and the new
adaptive variant. The phased trace alternates random-wide and hot-range
access every 65536 reads. Adaptive uses `BENCH_TILES * 4096` bytes as its
allocation budget (the original cache uses slightly more due to metadata).
The new telemetry distinguishes cache hits, requested computed reads, all
generated values (including hot-window materialization), evictions,
bypass reads, transitions, allocation and final mode
(0 direct, 1 sparse, 2 dense, 3 bypass, 4 hot).

Three-trial median access times on the development host, 200000 reads per
trial; checksum verified for each run:

| Workload | v0.2 cache | v0.3 adaptive | Direct |
| --- | ---: | ---: | ---: |
| 128 MiB affine random | 75.349 ms | 1.321 ms | 0.467 ms |
| 8 MiB mixed random, 16 rounds | 3925.046 ms | 13.118 ms | 9.500 ms |
| 8 MiB mixed phased, 16 rounds | 2640.794 ms | 13.021 ms | 9.850 ms |
| 8 MiB mixed hot, 16 rounds | 3.171 ms | 5.489 ms | 9.250 ms |
| 8 MiB mixed sequential, 16 rounds | 10.173 ms | 10.681 ms | 10.867 ms |

The adaptive affine path requested 176 bytes versus 1,052,768 bytes for the
v0.2 tile cache on this 64-bit host. In the mixed random trace, generated
values fell from 89,602,560 to 199,961. The hot and streaming traces expose
remaining performance trade-offs: fixed caching or direct evaluation can
still win. These are synthetic access-phase measurements under shared host
load, not a universal speedup or results measured on the Ryzen 9800X3D.

The original tests plus adaptive differential, budget, bounds, hot-window
promotion/retirement, bypass recovery, and overflow checks passed. ASan
and UBSan passed (leak detection disabled in the test environment).

## ID24 v0.4 — low-overhead adaptive userspace candidate

The v0.2 cache and v0.3 adaptive source remain unchanged. The v0.4 engine
in `runtime/adaptive_v4.c` implements the same API and allocation contract,
and is linked separately. It is not yet the kernel implementation.

- Interleave eight independent nonlinear mixer chains for batch generation.
- Recognize a sustained sequential stream before populating an aligned
  64-value block; otherwise generate only the requested value. Partial final
  blocks are bounded by the recipe count.
- Inspect locality every 1024 reads (with an overall 4096-read window);
  promote concentrated reusable ranges early, but avoid promoting a transient
  sequential scan. Retire hot ranges after 1024 consecutive misses or a
  low-hit window.
- Enter bypass sooner on wide low-reuse traces and reprobe after 8192 reads.
- Batch direct range evaluation, retaining the affine fast path.

Run `make -C oneproject test` and
`make -C oneproject bench-v4 BENCH_TRIALS=5`. The latter compares all five
original workloads, with identical inputs, compiler settings and checksums,
rotating fresh-process execution order. It returns failure if any v0.4 median
access time fails to beat v0.2 or final allocation exceeds v0.2.

Five-trial medians (ms), GCC 14.2.0, -O2, shared AMD EPYC 9V74 development host,
200000 reads, same workload sizes and budgets as v0.3:

| Workload | Eager | v0.2 | v0.3 | v0.4 | Direct |
|---|---:|---:|---:|---:|---:|
| Affine random | 4.024 | 57.525 | 1.086 | 1.076 | 0.408 |
| Mixed hot | 0.558 | 2.591 | 2.806 | 2.219 | 9.219 |
| Mixed sequential | 0.432 | 8.779 | 9.734 | 5.493 | 9.121 |
| Mixed random | 2.648 | 3452.577 | 10.736 | 10.080 | 9.562 |
| Mixed phased | 2.336 | 2270.378 | 11.179 | 8.263 | 9.600 |

All five access-phase medians beat v0.2 and v0.3 in this run.
The near-tie on affine access is within likely measurement noise.
Final requested allocation is 192 bytes for affine (99.982% below v0.2's
1,052,768 bytes), 810,824 bytes for hot and 549,056 bytes for the other
mixed workloads. The extra 16 bytes relative to v0.3's base descriptor
track streaming; the strict allocation upper bound stays 1,048,576 bytes.
Final allocation is not peak allocation; the reported process high-water
RSS may inherit the Python launcher's high-water mark and is not evidence
of memory superiority. Eager accesses exclude its potentially expensive
initialization. Direct remains faster on some workloads.

All original runtime tests passed on clean rebuild, as did v0.4's separate
full-array oracle, streaming, mixed ranges, tail-block and budget tests.
ASan and UBSan passed both v0.4 suites with leak detection disabled.
LeakSanitizer with detection enabled failed to initialize in the development
sandbox (ptrace restriction); leak freedom is not certified. No kernel
code, kernel configuration, or existing kernel version is changed.
Hardware counters, tail latency, real workload performance and Ryzen
9800X3D validation are outstanding. Raw measurements:
`bench/v4-development-results.txt`.

AI-assisted userspace development; human review is required before promotion
or DCO sign-off.

## ID24 v0.5 — fast dispatch and opt-in in-tree kernel evaluator

The v0.2, v0.3 and v0.4 userspace engines remain unchanged. The independent
`runtime/adaptive_v5.c` adds affine and resident hot/stream hit fast paths,
four independent scalar mixer chains, cache-line/block-aligned hot windows,
and sparse sampling of bypass traffic to detect renewed locality without
probing the cache on every read. Allocation remains bounded by the caller's
budget. The shared `include/recipe_v5.h` is a bounded integer evaluator,
not arbitrary executable input.

Fresh five-trial medians (ms), GCC 14.2.0 -O2, AMD EPYC 9V74 shared host,
same five workloads, 200000 reads, rotating process order:

| Workload | Eager | v0.2 | v0.3 | v0.4 | v0.5 | Direct |
|---|---:|---:|---:|---:|---:|---:|
| Affine random | 3.758 | 60.429 | 1.085 | 1.118 | 0.695 | 0.419 |
| Mixed hot | 0.606 | 2.598 | 2.849 | 2.346 | 2.099 | 9.440 |
| Mixed sequential | 0.432 | 10.670 | 12.122 | 7.812 | 6.094 | 9.330 |
| Mixed random | 3.123 | 3686.877 | 14.053 | 11.172 | 10.330 | 10.251 |
| Mixed phased | 2.219 | 2322.203 | 10.621 | 9.424 | 9.120 | 9.950 |

All five medians beat all three historical engines in this run. The
phased margin versus v0.4 is small and needs target-hardware confirmation.
These are access timings, excluding eager initialization; neither tail
latency nor production-workload superiority has been established. Raw
measurements: `bench/v5-development-results.txt`.

Final requested allocation: 192 B affine, 811200 B hot, 549056 B sequential
and random, 810176 B phased. All are below v0.2's 1052768 B.
v0.3 has a 16 B smaller descriptor; v0.4 used 376 B less in hot and
261120 B less at the sampled phased endpoint (v0.5 retains a hot window).
This is a time-memory tradeoff, not absolute superiority in every metric.
The maximum allocation budget stays at 1048576 B. RSS values may inherit
the host Python process high-water mark; do not interpret those as exact
runtime or kernel-owned memory.

Reproduce in a sparse checkout:

    make -C oneproject test
    make -C oneproject bench-v5 BENCH_TRIALS=5

The gate checks every median against v0.2/v0.3/v0.4 and checks final
allocation against v0.2. Correctness tests, shared evaluator comparison with
the serial oracle over all 0–64 rounds, ASan/UBSan (leak detection disabled),
and explicit malloc/calloc/free balance and allocation-failure tests passed.
The allocation wrapper is not a replacement for LeakSanitizer; LSan cannot
initialize under this environment's ptrace restriction.

### Kernel source integration (not yet validated)

The root Kconfig and Kbuild now expose `CONFIG_ONEPROJECT_ID24` (tristate,
default N). It can be built in or built as one module. The existing
`oneproject_memory` implementation is upgraded in place, so there is no
second competing device. The original affine ioctl remains compatible.
The new `ONEPROJECT_SET_RECIPE_V5` ioctl accepts the fixed recipe,
0–64 mixer rounds and a zero reserved field. Each mapping snapshots its
config, and each demand fault materializes one read-only, zero-padded page
using the same scalar batch evaluator. Existing root-only device permission,
mapping-size bound, and accounting are retained.

The userspace dynamic sparse/hot/bypass policy is **not** installed as a
global VM policy: ordinary mapped loads do not provide a per-read policy hook.
The kernel integration ports the evaluator and fault materialization only;
resident pages are not automatically evicted or regenerated under explicit
budget pressure. No change to default Linux memory behavior is intended.

No matching kernel headers or build tree are available in the development
environment. The kernel source has not been compiled or boot-tested; only
the userspace oracle and integration/benchmark executables were compiled.
Keep CONFIG_ONEPROJECT_ID24=N on daily kernels until disposable VM testing.
For a VM with the full matching kernel tree and normal signing policy, the
existing module instructions apply, followed by:

    make -C oneproject integration-v5
    make -C oneproject bench-kernel-v5

Run the latter two commands with access to the root-only test device.
The kernel benchmark reports first-touch and repeated resident-read
timings separately and validates checksums. Do not change host Secure Boot,
module-signing, permission or other security settings for this experiment.
Kernel promotion and assembly work remain gated on actual test evidence.

AI-assisted source; human review required before any kernel deployment or
DCO sign-off.


### ID24 v0.5.1 — kernel stability and shared fault backing

The userspace v0.5 engine is unchanged. The experimental device now retains
one immutable generated page per page index within each mapping lifetime.
Forked, split and moved VMAs sharing that mapping reuse its XArray-backed
pages; independently created mappings remain isolated. Concurrent faults
publish only fully initialized pages, use the winner's page, and release
losing allocations. Full pages skip redundant explicit zeroing; the
unwritten suffix of partial pages is explicitly zeroed before publication.
A pinned VMA reference protects the page index and retained page references
until final teardown. The legacy ioctl and root-only device mode remain.

A **1 GiB aggregate logical mapping reservation limit** now rejects additional
mappings with ENOMEM instead of allowing unlimited concurrent reservation.
It is a conservative bound on retained recipe data, not a total RSS or
physical memory guarantee. There is additional page-table/XArray/kernel
metadata and there may be transient duplicate candidates from racing faults.
Reservations and backing pages are retained until the last related VMA
closes, even after partial unmapping; they are not automatically reclaimed.
This can use more memory than v0.5 after partial unmapping or PTE discard.
It does not change global Linux memory management. The extra XArray lookup
and publication may make first-touch accesses slower; the expected benefit
is avoiding recomputation on shared or repeated faults, not faster resident
loads. Performance remains unmeasured until a live kernel test.

The module build detects CONFIG_CC_IS_CLANG and selects LLVM=1 when no
explicit compiler/toolchain override is supplied; LLVM=1 can also be passed
manually on CachyOS. Keep the same supported compiler as the target kernel.
The integration test now exercises unconfigured/invalid requests, offsets,
read-only enforcement, eight concurrent readers, forked mappings, fd
closure, VMA splits, and aggregate reservation rejection/release. The
benchmark also compares first parent PTE faults on fresh versus
child-materialized backing. Run in an isolated VM with matching headers:

    make -C oneproject test
    make -C oneproject module LLVM=1
    make -C oneproject .build/kernel_v5_bench
    sudo insmod oneproject/kernel/oneproject_memory.ko
    sudo oneproject/.build/kernel_v5_test
    sudo oneproject/.build/kernel_v5_bench
    sudo rmmod oneproject_memory

Only use LLVM=1 for a Clang-built kernel. Preserve the VM's signing policy.
The userspace tests and compilation of the extended harness pass on the
development host; kernel compilation and live integration are still
outstanding. This is not a production-ready or verified system-wide memory
policy. Do not deploy it to a daily kernel yet.


### ID24 v0.5.2 — adaptive materialization and fault profiling

The v0.5.1 kernel passed the first live CachyOS 7.4.0-6 VM integration
and 100 load/test/unload cycles. Its zero-round random median timings
were 2.466/8.268/30.204 ms for 8/32/128 MiB respectively; sequential
medians stayed around 0.7 ms. The original 228.894 ms 128 MiB outlier
was not reproduced. These are guest results and not bare-metal claims.

This experimental revision preserves the v0.5 userspace engine and
device ABI. It adds a bounded, two-level direct-index directory:
one small mapping-relative top directory and lazy 512-slot leaves.
A successful atomic publication owns the allocation ref, competing
allocations are released, and published entries remain immutable until
the final VMA closes. Directory allocation failure falls back to the
XArray. Leaf/page allocation failures return OOM for mandatory work;
speculative failures stop batching without failing an already inserted
primary page. The global 1 GiB logical reservation remains unchanged.
Directory/leaf metadata and transient concurrent candidates are extra.

The predictor recognizes successive observed fault indices, not
resident loads, and inserts up to 4 or 8 consecutive pages when this
pattern repeats. It stays inside both the original mapping and current
VMA, and uses single-page faults for recipes above 16 mixer rounds.
It can mispredict, increase memory use, or increase first-touch latency.
No background worker or permanent uncharged page pool is introduced;
allocator pooling is deferred until profiling supports it. The kernel
page allocator and GFP_KERNEL_ACCOUNT policy remain in use.

Load-time parameters (read-only while loaded):

- adaptive=0 profile=0: previous v0.5.1 fault routine (unmodified body).
- adaptive=1 batch_pages=1: directory only.
- adaptive=1 batch_pages=8: directory and adaptive batching (default).
- profile=1: aggregate lookup (including directory leaf creation),
  page allocation, recipe/tail initialization, publication, PTE
  insertion, and total fault-handler timing, plus generation/reuse/race
  and batch counters. Timing instrumentation changes performance and
  must not be included in the uninstrumented A/B score. The fault timer
  covers only the driver handler, not the enclosing generic VM path.
  Counters are global since module insertion; speculative insertion
  success includes an already installed PTE. Profile mode on adaptive=0
  uses an instrumented equivalent of the legacy path.

In the host checkout, build against matching headers:

    make -C oneproject test
    make -C oneproject module LLVM=1
    make -C oneproject .build/kernel_v5_test .build/kernel_v5_bench
    vng -r --cpus 8 --memory 8G

Inside the fresh disposable VM, from the repository root:

    sudo python3 oneproject/bench/validate_v52.py --trials 5 --stress 100 --profile
    sudo dmesg | grep -iE 'BUG:|Oops:|panic|WARNING:|use-after-free|corruption|KASAN|oneproject'

The runner checks the guest hostname, requires a previously unloaded
module, tests each variant, rotates fresh module runs, performs
same-workload medians and separate profiling, then tests 100
load/integration/unload cycles under adaptive mode. It also prints
process fault counts (including userspace startup and oracle work,
not solely the timed driver path). Compare the directory-only and
adaptive rows to identify costs and benefits of batching separately.
The extended integration suite checks nonzero offsets, split/inaccessible
VMA boundaries, partial final pages and directory leaf boundaries in
addition to previous concurrency, fork and reservation tests.

Development-host userspace correctness and harness compilation pass.
Matching kernel headers are unavailable in this environment: v0.5.2
kernel compilation, live correctness, timings and stress are not yet
verified. Do not load this experimental build on a daily-use kernel.


### ID24 v0.5.3 — opt-in zero-demand-fault mappings

Live v0.5.2 validation passed all three modes and 100 stress cycles.
On a 128 MiB sequential affine trace the instrumented fault-handler count
fell from 391 to 52. The direct-directory-only random median was
25.551 ms versus 28.292 ms legacy and 26.378 ms full adaptive.
These are measured guest results, not bare-metal or statistical guarantees.

The new prepopulate=1 load-time parameter creates complete read-only
eligible mappings during mmap instead of servicing demand faults.
It uses vm_insert_pages() in batches of 64 to amortize PTE locking.
The unpublished mapping can install direct-directory entries without
atomic read-modify-write operations; release publication and retained
backing references preserve normal lifetime behavior. It uses the
same GFP_KERNEL_ACCOUNT allocation policy, not an unaccounted page
pool. Linux's bulk page allocator falls back to single-page allocation
when memory cgroup accounting is active, so this release does not
bypass accounting to obtain higher throughput.

prepopulate defaults to off. prepopulate_limit_mib defaults to 128,
clamped at 1024; larger or non-readable mappings remain lazy.
Applications can request just the known working-set range using the
existing mmap length/offset API. Complete eager mapping requires physical
backing for all mapped pages, even if never read; it is not better than
lazy mapping for a sparse unknown access pattern. The zero-fault claim
is for the ID24 handler on fresh eligible mappings before PTE invalidation,
not all CPU/TLB/OS faults or permanent zero faults after mprotect/fork/
reclamation. The fallback remains available. The 1 GiB aggregate logical
reservation and read-only/zero-tail guarantees remain.

v0.5.3.1 explicitly rolls back unpublished mappings when prepopulation
fails. The first v0.5.3 guest run passed normal modes but failed the
maximum-size reservation check after injected errors. The driver now
detaches private state and releases its backing references and logical
reservation before returning the error, rather than relying on a close
callback that might not run. Any inserted PTEs retain independent page
references until the core mmap failure path removes them. A subsequent
close callback is harmless. The runner also verifies zero reserved bytes
after correctness and stress runs, and checks the injected PTE count. The VM-only
prepopulate_fail_after=3 load option intentionally fails after three
installed PTEs on larger eligible mappings. The test performs sixteen
failures then reserves the entire 1 GiB as a lazy mapping to detect a
reservation leak. The failure option must remain zero outside this test.

From host:

    make -C oneproject test
    make -C oneproject module LLVM=1
    make -C oneproject .build/kernel_v53_bench
    vng -r --cpus 8 --memory 8G

Inside a fresh VM, from repo root:

    sudo python3 oneproject/bench/validate_v53.py --trials 5 --stress 100
    sudo dmesg | grep -iE 'BUG:|Oops:|panic|WARNING:|use-after-free|corruption|KASAN|oneproject'

The runner alternates the previous lazy policy and explicit prepopulation,
compares init, read, and their per-run sum (unmap and oracle excluded), tests
full and explicitly windowed sequential mappings and random mappings,
then separately validates that profiled fresh reads required exactly zero
ID24 handler calls and the expected number of installed pages. It tests
injected partial mmap failure and repeats 100 load/test/unload cycles.
The window and full mappings are different memory contracts; compare like
with like for performance claims. The zero-fault gate does not require
a speed win; the uninstrumented total median reveals whether shifting
work to mmap actually improved end-to-end cost.

All userspace tests and new harness compilation pass locally. Kernel
compilation, partial-failure cleanup, zero-fault gate, and performance
are unverified until run on matching kernel in a disposable VM.

### ID24 v0.5.3.1 — debug-kernel stability qualification

The first guest run of the rollback fix passed all integration tests,
16 injected partial-map failures followed by a 1 GiB reservation,
all eight zero-handler-call gates and 100 load/unload cycles. The
prepopulation policy won six of eight timing cases, not all of them.
This is not a guarantee against kernel panics.

The next stage uses two **separate VM-only kernels**, built from the full
1Project kernel checkout with matching external modules:

* Generic KASAN + Lockdep + kmemleak.
* Strict KCSAN + Lockdep.

On CachyOS, install missing build requirements via the normal package
manager (a full system upgrade is included to avoid partial upgrades):

    sudo pacman -Syu --needed base-devel clang llvm lld bc flex bison openssl libelf virtme-ng qemu-base virtiofsd

Reboot if your normal system update requires it. From the repo root:

    bash oneproject/bench/build_debug_vm.sh kasan

The script builds in ~/.cache/oneproject-debug/kasan, never installs a
kernel or module onto the host, and boots the result through virtme-ng
with a read-only host root. The guest command is printed before launch:

    sudo python3 oneproject/bench/validate_debug.py --profile kasan --module "$HOME/.cache/oneproject-debug/kasan/id24/kernel/oneproject_memory.ko"

Run the second profile in a separate fresh VM after exiting the first
with Ctrl+D:

    bash oneproject/bench/build_debug_vm.sh kcsan

    # Inside the new VM:
    sudo python3 oneproject/bench/validate_debug.py --profile kcsan --module "$HOME/.cache/oneproject-debug/kcsan/id24/kernel/oneproject_memory.ko"

Each run validates the exact kernel configuration, tests all three
mapping policies plus partial insertion failure, runs 100 additional
load/test/unload cycles, and stresses adaptive and prepopulated mappings
for 15 minutes each with four concurrent workers. Workers fault and
validate every page in variable 8–16 MiB mappings, exercise nonzero
offsets, nonlinear recipes, fork, VMA protection changes and splitting.
The VM cgroup uses a touched 384 MiB anonymous ballast, 352 MiB high
threshold and 768 MiB maximum; the runner requires actual high events,
no cgroup OOM and zero logical reservations after each batch. This is
bounded cgroup pressure, not deliberate guest-wide OOM. KASAN runs also
scan kmemleak before and after the workload. Kernel log diagnostics or
lost log coverage fail the gate even when the report might be unrelated
to ID24. KCSAN is sampled and kmemleak is heuristic: a pass is evidence,
not proof of absence of bugs.

For a quick smoke run, append --cycles 3 --pressure-seconds 10 to the
guest command. For longer soak testing, use --pressure-seconds 3600
(two hours of pressure per profile). A panic/hang or incomplete
validation is a failure, not a pass. Do not load these builds on the host.

The standalone userspace harness has been compiled and its Python/shell
syntax checked; debug kernel builds and live qualification remain
unverified until the two VM runs are completed.

### ID24 automatic native memory path — lossless codec (experimental)

This is an additive change to the normal Linux memory reclaim path, not a
replacement for arbitrary resident RAM. New kernel configurations enable
zswap by default when swap is supported and select the built-in ID24
crypto compressor. Explicit prior configuration choices remain possible.

* Exact affine 64-bit sequences, including constants and unsigned wrap,
  are encoded as 21-byte descriptors (tag, length, base, stride). Every
  word is checked before accepting a recipe; there is no approximation.
* Other compressible pages use standard lossless LZ4 with a format tag.
* Incompressible input returns a compression failure to zswap. Existing
  kernel zswap handling retains the uncompressed page where permitted or
  falls back to the ordinary reclaim/swap path. No bytes are discarded.
* Normal resident pages and application mmap/malloc semantics are unchanged.
  No speedup is promised for a workload that never reclaims anonymous RAM.

The codec is internal, native-endian, and not a persistent storage format.
Its LZ4 tag consumes one byte and exact detection incurs a small scan on
candidates; measure end-to-end cost before treating it as an improvement.
Optional counters (id24.profile=1) are intended for validation, not timing.

From the full host checkout, build and boot a non-sanitized native VM:

    JOBS=14 bash oneproject/bench/build_debug_vm.sh native

Inside this fresh VM:

    cat /sys/module/zswap/parameters/compressor
    sudo python3 oneproject/bench/validate_native.py

The test requires default ID24 selection, read-only VM root, and an
unused guest RAM disk at /dev/ram0; it refuses to run on a normal host.
It creates temporary guest-only swap, faults standard anonymous mappings,
requests normal pageout using MADV_PAGEOUT, verifies every byte after
access, checks that affine/LZ4/incompressible codec counters advanced,
then disables swap. It does not open or load the old ID24 device. The
same test can be run independently in newly rebuilt KASAN and KCSAN VMs
before their original device stress suite. Do not run against a host disk.

A regular application's data uses this path only when Linux actually
swaps pages (a configured swap backend is required). The old mapping
device keeps its original ABI and remains separately opt-in. For A/B
experiments in a fresh VM use zswap.compressor=lz4 or zswap.enabled=0
on the kernel command line; the latter restores the normal non-zswap
path. These options do not change installed host settings.

Local validation: 6,000 differential codec cases, malformed-input
bounds checks, and userspace integration harness compilation pass.
Userspace ASan (leak checking unavailable under the local execution
environment) and UBSan passed the codec cases. Full kernel compilation,
transparent live pageout and kernel sanitizer tests remain unverified. No production or bare-metal deployment is claimed.

### Native computation-on-demand memory — reclaimable recipe objects

This is distinct from the automatic ID24 zswap codec. The new default
ONEPROJECT_ID24_NATIVE=y builds the recipe engine into the kernel, not
an external module. Its root-only control device creates unique,
immutable, LSM-initialized anonymous file descriptors; the objects use
ordinary Linux filemap VM operations and clean page-cache folios.
The existing device and zswap codec remain separate experiments.

* Create a recipe object using ONEPROJECT_CREATE_RECIPE_FD. No data
  pages are allocated at object creation; only a bounded descriptor
  and normal filesystem metadata are needed.
* Read with ordinary read/pread or read-only MAP_SHARED mmap. Linux
  filemap calls read_folio to materialize only needed pages (normal
  file-cache behavior applies), with exact arithmetic and zero tail.
* Clean folios carry no private backing-page reference, can be reclaimed
  by the VM, and are recreated from the immutable recipe. No compression
  or swap backend is needed for recipe files. Explicit POSIX_FADV_DONTNEED
  discards eligible clean unmapped folios using normal invalidation,
  retrying after a global drain of deferred per-CPU LRU references
  if the requested range remains cached after initial invalidation.
  This is a best-effort hint; pinned, mapped, or busy pages can remain.
* Each object has a unique inode, an independent recipe and a read-only
  descriptor. VMAs pin the file; the last file release frees the recipe
  and logical accounting. The aggregate object budget is 1 GiB, separate
  from the old device's mapping budget. Arbitrary writable anonymous
  memory still uses the conventional allocator; Linux cannot infer an
  arbitrary program's future data from a bare malloc or mmap request.

Build from the host, then boot the disposable VM:

    JOBS=14 bash oneproject/bench/build_debug_vm.sh native

In the new guest from the checkout root:

    sudo python3 oneproject/bench/validate_recipe.py

The runner first tests ordinary read/pread, exact sparse readback,
initial zero resident pages, full and range cache discard and regeneration, bounds,
permissions, distinct recipes and fork/close lifetime. It then uses the
installed, unmodified Sysbench executable with a LuaJIT/C custom workload
for three modes: eager ordinary RAM, native recipe file, and direct
userspace recompute. All modes perform identical deterministic reads and
checksum verification on fresh 128 MiB logical arrays. Sequential/random
patterns and zero/16 mixing rounds are compared over multiple runs;
reported times include initialization, access, and cleanup. This measures
ID24's actual intended workload, not the stock Sysbench memory test's
already-materialized arbitrary buffer. Profiling counters are enabled in
this validation guest and add some cost; do not overstate speed results.

For a quick integration-only run use --validate-only; for one manual
Sysbench case, from the repository root:

    sudo sysbench oneproject/bench/id24_sysbench.lua --threads=1 --events=5 --time=0 --id24-mode=native --id24-mib=128 --id24-pattern=sequential --id24-rounds=16 run

The native mmap baseline passed live guest correctness and all 180
Sysbench events on a Ryzen 7 9800X3D (8 guest vCPUs, 8 GiB). Median
total times in ms for eager/native mmap/direct, respectively, were
45.395/0.552/0.089 (sequential 0 rounds), 25.225/45.686/0.383
(random 0), 199.990/2.622/4.462 (sequential 16), and
204.039/216.088/5.301 (random 16). These are sparse synthetic access
results, not general memory bandwidth or whole-system speedups.

### Native ID24: sparse reads, random gather and readiness gates

The previous mmap mode and benchmark remain available unchanged in the
comparison. New paths target sparse random access, which previously
materialized almost the whole array for 200,000 scattered reads:

* Ordinary read/pread/preadv requests of at most 512 bytes compute just
  the relevant values, including unaligned byte ranges and EOF. Larger
  reads and mapped loads still use the normal reclaimable filemap path.
* ONEPROJECT_GATHER_RECIPE on a recipe fd takes up to 1,024 indices per
  call and returns exact values in the same user array. It validates
  bounds before copying output and allocates no recipe data pages.
  Its bounded staging allocation is charged to the memory cgroup.
  Four independent scalar mixer chains are interleaved to improve
  instruction-level parallelism without relying on SIMD/FPU state.
  This is an explicit new API, not a transparent speedup of mmap loads.
* The Sysbench matrix compares eager, native mmap, direct and gather,
  retaining the same reads, seeds and checksums. It reports separate
  random-access speed gates instead of treating correctness as speed.
* A completely unmodified `dd` process consumes either an eager memfd
  or native recipe fd through stdin using standard reads and seeks. The
  test checks exact output, zero native data-page generation, and total
  time including input creation and process launch. This demonstrates
  compatibility for supplied recipe input, not automatic discovery of
  arbitrary applications' data semantics.

Run the regular native VM build and validation as above. Then exit the
VM and build each debug profile separately from the host:

    env JOBS=14 bash oneproject/bench/build_debug_vm.sh kasan

In that guest:

    sudo python3 oneproject/bench/validate_recipe_stress.py --profile kasan --seconds 900

Exit, build the KCSAN profile on the host, then in that guest run:

    sudo python3 oneproject/bench/validate_recipe_stress.py --profile kcsan --seconds 900

The bounded stress runner verifies config/Lockdep and logs, exact
readback under cgroup-v2 reclaim, concurrent lifetime churn, and zero
outstanding reservation. KASAN also checks kmemleak. All tests must run
inside the read-only-root guest. Passing finite runs is evidence, not
a guarantee of daily-driver stability. New kernel paths require live
VM validation; ordinary writable malloc/mmap memory is not automatically
translated into recipes.

The shared native evaluator is also tested by `make -C oneproject test`:
8,320 deterministic randomized gather cases and 41,488 byte-range cases,
including every round count, invalid indices, EOF, unaligned reads, zero
stride, overflow and guard sentinels. ASan/UBSan passed this userspace
test with leak detection disabled because the executor cannot run LSan
under its tracing environment; the evaluator itself uses no heap.
On this development executor, two scalar-only local comparisons gave
~1.98–2.09x at 16 rounds, ~2.22–2.88x at 32, ~2.47–3.27x at 48,
~2.52–2.87x at 64, and ~0.97–1.14x at zero rounds. Reproduce with
`make -C oneproject bench-native-eval` on x86. These timings exclude
syscalls, faults and scheduling, and are not Ryzen guest measurements.
