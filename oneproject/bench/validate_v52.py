#!/usr/bin/env python3
"""VM-only ID24 module A/B, profile, and load/unload stress runner."""
import argparse
from collections import defaultdict
from contextlib import contextmanager
import os
from pathlib import Path
import re
import resource
import socket
from statistics import median
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
MODULE = ROOT / "kernel/oneproject_memory.ko"
BUILD = ROOT / ".build"
SYS = Path("/sys/module/oneproject_memory")
MODES = {
    "baseline": ["adaptive=0", "batch_pages=1"],
    "directory": ["adaptive=1", "batch_pages=1"],
    "adaptive": ["adaptive=1", "batch_pages=8"],
}
ACCESS = re.compile(r"access=([0-9.]+) ms")


def run(*args):
    before = resource.getrusage(resource.RUSAGE_CHILDREN)
    result = subprocess.run([str(a) for a in args], check=True,
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                            text=True)
    print(result.stdout, end="", flush=True)
    if Path(str(args[0])).name in ("memory_bench", "kernel_v5_bench"):
        after = resource.getrusage(resource.RUSAGE_CHILDREN)
        print(f"PROCESS faults minor={after.ru_minflt-before.ru_minflt} "
              f"major={after.ru_majflt-before.ru_majflt}", flush=True)
    return result.stdout


@contextmanager
def loaded(mode, profile=False):
    if SYS.exists():
        raise RuntimeError("module already loaded; unload it in the VM first")
    run("insmod", MODULE, *MODES[mode], f"profile={int(profile)}")
    try:
        yield
    finally:
        run("rmmod", "oneproject_memory")
        if SYS.exists():
            raise RuntimeError("module remains loaded")


def access_ms(line_body):
    match = ACCESS.search(line_body)
    if match is None:
        raise RuntimeError(f"missing access timing: {line_body}")
    return float(match.group(1))


def measurements():
    out = run(BUILD / "kernel_v5_bench")
    for line in out.splitlines():
        if line.startswith("kernel-v5 "):
            yield " ".join(line.split()[1:4]), access_ms(line)
        elif line.startswith("kernel inherited backing "):
            yield " ".join(line.split()[1:4]), access_ms(line)
    for mib in (8, 32, 128):
        count = mib * 1024 * 1024 // 8
        for pattern in ("sequential", "random"):
            out = run(BUILD / "memory_bench", "kernel", count,
                      200000, 256, pattern, 0)
            yield f"affine {mib}MiB {pattern}", access_ms(out)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--trials", type=int, default=5)
    parser.add_argument("--stress", type=int, default=100)
    parser.add_argument("--profile", action="store_true")
    args = parser.parse_args()
    if not 1 <= args.trials <= 30 or not 0 <= args.stress <= 1000:
        parser.error("trials must be 1-30, stress 0-1000")
    if os.geteuid() != 0 or socket.gethostname() != "virtme-ng":
        parser.error("run as root inside the disposable virtme-ng VM only")
    for p in (MODULE, BUILD / "kernel_v5_test", BUILD / "kernel_v5_bench",
              BUILD / "memory_bench"):
        if not p.is_file():
            parser.error(f"missing host-built file {p}")
    if SYS.exists():
        parser.error("unload previous oneproject_memory module inside the VM first")
    modes = list(MODES)
    times = defaultdict(dict)
    for mode in modes:
        print(f"CORRECTNESS {mode}", flush=True)
        with loaded(mode):
            run(BUILD / "kernel_v5_test")
    for trial in range(args.trials):
        order = modes[trial % len(modes):] + modes[:trial % len(modes)]
        for mode in order:
            print(f"TRIAL {trial + 1}/{args.trials} {mode}", flush=True)
            with loaded(mode):
                for key, value in measurements():
                    times[key].setdefault(mode, []).append(value)
    print("\nMEDIAN access ms (no instrumentation):", flush=True)
    print(f"{'workload':35} {'baseline':>10} {'directory':>10} {'adaptive':>10} {'ratio':>10}")
    for key, values in times.items():
        base, directory, adaptive = (median(values[m]) for m in modes)
        ratio = base / adaptive if adaptive else float("inf")
        print(f"{key:35} {base:10.3f} {directory:10.3f} {adaptive:10.3f} {ratio:9.2f}x")
    if args.profile:
        for mode in modes:
            for pattern in ("random", "sequential"):
                print(f"PROFILE {mode} zero-round 128MiB {pattern}", flush=True)
                with loaded(mode, profile=True):
                    run(BUILD / "memory_bench", "kernel", 16777216,
                        200000, 256, pattern, 0)
                    print((SYS / "parameters/profile_stats").read_text(), end="", flush=True)
    for i in range(args.stress):
        with loaded("adaptive"):
            run(BUILD / "kernel_v5_test")
        print(f"STRESS CYCLE {i+1}/{args.stress}: PASS", flush=True)
    print("ID24 v0.5.2 validation completed; inspect guest dmesg independently.", flush=True)


if __name__ == "__main__":
    try:
        main()
    except (RuntimeError, OSError, subprocess.CalledProcessError) as exc:
        if isinstance(exc, subprocess.CalledProcessError):
            print(exc.stdout or "", file=sys.stderr)
        sys.exit(f"VALIDATION FAILED: {exc}")
