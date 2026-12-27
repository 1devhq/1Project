<div align="center">

<img src="https://raw.githubusercontent.com/1devhq/1Project/master/.github/oneproject-banner.svg" alt="The 1Project — experimental computing" width="100%">

[![Stage: experimental](https://img.shields.io/badge/stage-experimental-51d6ae?style=flat-square)](#status)
[![Base: Linux 7.4](https://img.shields.io/badge/base-Linux%207.4-4cb6fd?style=flat-square)](#development)
[![License: GPL--2.0](https://img.shields.io/badge/kernel-GPL--2.0-9bafc3?style=flat-square)](COPYING)

**One project. A new model of computing.**

[Research](#research) · [Architecture](#architecture) · [Development](#development) · [Status](#status)

</div>

## A different way to compute

The 1Project is an independent experimental Linux kernel and runtime initiative
exploring new computing primitives: representing intent, preserving computation,
reconstructing data on demand, and distributing work across CPU and GPU
resources. Existing Linux compatibility is a design constraint, not a promise
that experimental features transparently accelerate every application.

This repository preserves the Linux kernel foundation. Research lives on a
separate branch, with independent experiments and measurable results rather than
unverified universal performance claims.

## Research

| ID | Program | Research objective |
|:---:|---|---|
| 01 | Intent-Based Computing | Represent objectives and compose application capabilities |
| 02 | Computational Inheritance | Reuse verified computational knowledge across execution contexts |
| 03 | Self-Evolving Software | Generate, validate and select improved implementations |
| 04 | Universal Semantic Memory | Represent information relationships as an accessible system service |
| 14 | Dependency-Agnostic Execution | Compute symbolically while dependencies remain unresolved |
| 15 | Reusable Execution Graphs | Preserve and reuse optimized, validated dependency structures |
| 18 | Memory Without Addresses | Explore identity-based logical memory on existing hardware |
| 19 | Autonomous Parallelization | Discover safe parallel work and distribute it across resources |
| 24 | Computation-on-Demand Memory | Materialize reconstructible memory only when accessed |
| 25 | SatenFoid Encoded Execution | Execute compact computational representations with CPU/GPU backends |

## Architecture

```text
  Existing Linux applications       1Project-aware applications
                |                               |
                +---------- Runtime ------------+
                    |      |       |       |
                 Intent  Graphs  Memory  Evolution
                    |      |       |       |
                +---- Experimental Linux interfaces ----+
                |       Scheduler / VM / IPC / VFS       |
                +----------- Linux base -----------------+
                          |               |
                       CPU / RAM      GPU / VRAM
```

The runtime handles high-level analysis and generated code in userspace.
Kernel experiments expose bounded primitives and isolate resources. Hardware
specificity is deliberate: GPU offloading must amortize transfer and launch
costs, and fixed CPU/GPU silicon cannot acquire new native instruction
semantics merely through kernel changes.

## Status

| Component | State |
|---|---|
| Upstream baseline | Linux v7.4 pinned on research branch |
| Research architecture | Initial specification |
| ID 24 computation-on-demand memory | Recipe device VM-validated; automatic lossless zswap codec implemented, native VM validation pending |
| Kernel module and VM integration | Pending build and validation |
| Other research subsystems | Proposed |
| GPU / SatenFoid execution | Proposed; no compatibility or speedup claimed |

## Development

The research source, experimental module and test instructions are located in
[oneproject/](https://github.com/1devhq/1Project/tree/1project/7.4-experimental/oneproject).

```sh
git clone --branch 1project/7.4-experimental --single-branch https://github.com/1devhq/1Project.git
cd 1Project
make -C oneproject test
```

Kernel-level testing belongs in a disposable VM with an unmodified baseline.
Existing kernel installation and boot configuration are not changed by the
userspace tests.

## Upstream and licensing

The 1Project is an independent research fork of Linux, not an upstream
kernel release. The original [Linux README](https://github.com/1devhq/1Project/blob/master/README),
[license](https://github.com/1devhq/1Project/blob/master/COPYING), and
[documentation](https://github.com/1devhq/1Project/tree/master/Documentation)
are preserved. Existing source retains its original licensing; experimental
kernel code is GPL-2.0-only.

<div align="center">
<sub>1DEV · Experimental computing research</sub>
</div>
