#!/usr/bin/env python3
"""Compare lazy v0.5.2 against v0.5.3 zero-demand-fault prepopulation."""
import argparse
from collections import defaultdict
import os
import re
import socket
from statistics import median
import subprocess
import sys
from validate_v52 import BUILD, MODULE, SYS, MODES, loaded, run

MODES["prepop"] = ["adaptive=1", "batch_pages=8", "prepopulate=1"]
MODES["prepop_fail"] = MODES["prepop"] + ["prepopulate_fail_after=3"]
CASES = [
    (8, "random", "full", 0),
    (32, "random", "full", 0),
    (128, "random", "full", 0),
    (8, "sequential", "full", 0),
    (128, "sequential", "full", 0),
    (128, "sequential", "window", 0),
    (8, "random", "full", 16),
    (8, "sequential", "window", 16),
]


def benchmark(case):
    out = run(BUILD / "kernel_v53_bench", *case)
    def field(name):
        m = re.search(rf"\b{name}=([0-9.]+)", out)
        if not m:
            raise RuntimeError(f"missing {name} in {out}")
        return float(m.group(1))
    return tuple(field(k) for k in ("init", "access", "total", "mapped"))


def assert_released():
    stats = (SYS / "parameters/profile_stats").read_text()
    print(stats, end="", flush=True)
    reserved = re.search(r"\breserved_bytes=(\d+)", stats)
    if not reserved or int(reserved.group(1)) != 0:
        raise RuntimeError("logical reservation was not fully released")
    return stats


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--trials", type=int, default=5)
    parser.add_argument("--stress", type=int, default=100)
    args = parser.parse_args()
    if not 1 <= args.trials <= 30 or not 0 <= args.stress <= 1000:
        parser.error("trials must be 1-30 and stress 0-1000")
    if os.geteuid() != 0 or socket.gethostname() != "virtme-ng":
        parser.error("run as root inside the disposable virtme-ng VM only")
    for p in (MODULE, BUILD / "kernel_v5_test", BUILD / "kernel_v53_bench"):
        if not p.is_file():
            parser.error(f"missing host-built file {p}")
    if SYS.exists():
        parser.error("unload previous module in VM first")
    for mode in ("adaptive", "prepop"):
        print(f"CORRECTNESS {mode}", flush=True)
        with loaded(mode):
            run(BUILD / "kernel_v5_test")
            assert_released()
    with loaded("prepop_fail", profile=True):
        try:
            run(BUILD / "kernel_v5_test", "--prepop-failure")
        finally:
            print((SYS / "parameters/profile_stats").read_text(), end="", flush=True)
        stats = assert_released()
        if not re.search(r"\bprepop_pages=49\b", stats) or not re.search(r"\bprepop_mappings=1\b", stats):
            raise RuntimeError("partial-insertion failure injection did not exercise expected PTEs")
        print("RESERVATION ROLLBACK: PASS", flush=True)

    results = defaultdict(lambda: defaultdict(list))
    for i in range(args.trials):
        order = ("adaptive", "prepop") if i % 2 == 0 else ("prepop", "adaptive")
        for mode in order:
            print(f"TRIAL {i+1}/{args.trials} {mode}", flush=True)
            with loaded(mode):
                for case in CASES:
                    results[case][mode].append(benchmark(case))
    print("\nUNINSTRUMENTED MEDIANS (ms); total median is per-run init+access")
    print(f"{'workload':35} {'lazy init':>10} {'lazy read':>10} {'lazy total':>10} "
          f"{'eager init':>10} {'eager read':>10} {'eager total':>10} {'total ratio':>11}")
    for case, modes in results.items():
        lazy, eager = ([median(row[j] for row in modes[m]) for j in range(3)]
                       for m in ("adaptive", "prepop"))
        print(f"{' '.join(map(str,case)):35} {lazy[0]:10.3f} {lazy[1]:10.3f} {lazy[2]:10.3f} "
              f"{eager[0]:10.3f} {eager[1]:10.3f} {eager[2]:10.3f} {lazy[2]/eager[2]:10.2f}x")
    print("\nZERO ID24 FAULT HANDLER GATE (separate instrumented runs)")
    for case in CASES:
        with loaded("prepop", profile=True):
            _, _, _, mapped = benchmark(case)
            stats = (SYS / "parameters/profile_stats").read_text()
            print(stats, end="", flush=True)
            faults = re.search(r"^fault calls=(\d+) ns=", stats, re.M)
            installed = re.search(r"\bprepop_pages=(\d+)", stats)
            mappings = re.search(r"\bprepop_mappings=(\d+)", stats)
            if (not faults or int(faults.group(1)) != 0 or not installed or
                int(installed.group(1)) != int(mapped)//os.sysconf("SC_PAGE_SIZE") or
                not mappings or int(mappings.group(1)) != 1):
                raise RuntimeError(f"zero-fault gate failed for {case}")
            print(f"ZERO FAULTS {case}: PASS", flush=True)
    for i in range(args.stress):
        with loaded("prepop"):
            run(BUILD / "kernel_v5_test")
            assert_released()
        print(f"STRESS CYCLE {i+1}/{args.stress}: PASS", flush=True)
    print("v0.5.3 zero-fault and integration gates passed; inspect guest dmesg.", flush=True)


if __name__ == "__main__":
    try:
        main()
    except (RuntimeError, OSError, subprocess.CalledProcessError) as exc:
        if isinstance(exc, subprocess.CalledProcessError):
            print(exc.stdout or "", file=sys.stderr)
        sys.exit(f"VALIDATION FAILED: {exc}")
