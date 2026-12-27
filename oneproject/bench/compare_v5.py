# SPDX-License-Identifier: GPL-2.0-only
"""Fresh-process, interleaved comparison of immutable v0.2/v0.3/v0.4 and v0.5."""
import pathlib
import re
import statistics
import subprocess
import sys

build = pathlib.Path(sys.argv[1]).resolve()
trials = int(sys.argv[2])
if trials < 1:
    raise ValueError("positive trial count required")
modes = [("eager", "memory_bench", "eager"),
         ("v0.2", "memory_bench", "cache"),
         ("v0.3", "memory_bench", "adaptive"),
         ("v0.4", "memory_bench_v4", "adaptive"),
         ("v0.5", "memory_bench_v5", "adaptive"),
         ("direct", "memory_bench", "direct")]
workloads = [("affine-random", 16777216, "random", 0)] + [
    (p, 1048576, p, 16) for p in ("hot", "sequential", "random", "phased")]
all_pass = True
for label, count, pattern, rounds in workloads:
    results = {name: [] for name, _, _ in modes}
    memory = {}
    checksums = set()
    for trial in range(trials):
        order = modes[trial % len(modes):] + modes[:trial % len(modes)]
        for name, exe, mode in order:
            out = subprocess.check_output(
                [str(build / exe), mode, str(count), "200000", "256",
                 pattern, str(rounds)], text=True)
            print(f"{label} {name}: {out.strip()}", flush=True)
            results[name].append(float(re.search(r"access=([\d.]+)", out)[1]))
            checksums.add(re.search(r"checksum=(\d+)", out)[1])
            allocated = re.search(r"allocated=(\d+)", out)
            if allocated:
                memory[name] = max(memory.get(name, 0), int(allocated[1]))
    if len(checksums) != 1:
        raise RuntimeError("cross-version checksum mismatch")
    med = {name: statistics.median(values) for name, values in results.items()}
    passed = (med["v0.5"] < min(med[v] for v in ("v0.2", "v0.3", "v0.4"))
              and memory["v0.5"] <= memory["v0.2"])
    all_pass &= passed
    print(f"MEDIAN {label}: {med} final_allocated_max={memory} "
          f"beats_all={'YES' if passed else 'NO'}", flush=True)
print(f"OVERALL v0.2/v0.3/v0.4 access + v0.2 allocation gate: {'PASS' if all_pass else 'FAIL'}")
sys.exit(0 if all_pass else 1)
