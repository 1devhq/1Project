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

The ID 24 experiment is implemented as an opt-in kernel module, not a
replacement memory manager. All other entries remain research work, not
implemented features. SatenFoid's actual encoding format and integration are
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
