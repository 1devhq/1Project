#!/usr/bin/env python3
"""Guest-only sustained stress for the built-in native recipe engine."""
import argparse
from pathlib import Path
import subprocess
import sys
import time

import validate_debug as debug
import validate_recipe as recipe


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--profile", required=True, choices=("kasan", "kcsan"))
    p.add_argument("--seconds", type=int, default=900, help="minimum stress duration")
    p.add_argument("--workers", type=int, default=2)
    a = p.parse_args()
    if not 10 <= a.seconds <= 14400 or not 1 <= a.workers <= 2:
        p.error("seconds 10–14400, workers 1–2")
    debug.guard(a.profile)
    debug.log_check(require_marker=False)
    Path("/dev/kmsg").write_text("<6>" + debug.MARKER + "\n")
    if a.profile == "kasan":
        debug.scan_leaks()
    recipe.run(sys.executable, Path(__file__).with_name("validate_recipe.py"), "--validate-only")
    iterations = 0
    with debug.pressure_group() as (cg, ballast):
        deadline = time.monotonic() + a.seconds
        before = debug.event_counts(cg)
        while time.monotonic() < deadline or not iterations:
            # Materialize near-full random working sets to exercise reclaim.
            # Strict idle-cache residency assertions run outside pressure.
            for command in (["sysbench", recipe.ROOT / "oneproject/bench/id24_sysbench.lua",
                             "--threads=1", "--events=1", "--time=0", "--id24-mode=native",
                             "--id24-mib=128", "--id24-rounds=0", "--id24-pattern=random", "run"],
                            ["sysbench", recipe.ROOT / "oneproject/bench/id24_sysbench.lua",
                             "--threads=1", "--events=1", "--time=0", "--id24-mode=gather",
                             "--id24-mib=128", "--id24-rounds=16", "--id24-pattern=random", "run"]):
                children = []
                try:
                    for _ in range(a.workers):
                        children.append(debug.enter(cg, *command, cwd=recipe.ROOT))
                    for child in children:
                        if child.wait(timeout=300):
                            raise RuntimeError(f"native stress worker failed: {child.returncode}")
                finally:
                    for child in children:
                        debug.stop(child)
                if recipe.stats()["reserved_bytes"]:
                    raise RuntimeError("native recipe reservation leak")
                if ballast.poll() is not None:
                    raise RuntimeError("memory pressure ballast exited")
                debug.log_check()
            iterations += 1
            print(f"NATIVE STRESS iteration={iterations} {debug.event_counts(cg)}", flush=True)
        after = debug.event_counts(cg)
        stat = dict(line.split() for line in (cg / "memory.stat").read_text().splitlines())
        if after["high"] <= before["high"] or int(stat.get("pgscan", 0)) == 0:
            raise RuntimeError("actual reclaim pressure was not observed")
        if any(after.get(k, 0) for k in ("oom", "oom_kill", "oom_group_kill")):
            raise RuntimeError("unexpected cgroup OOM")
        print((cg / "memory.pressure").read_text(), flush=True)
    if a.profile == "kasan":
        debug.scan_leaks()
    recipe.run(sys.executable, Path(__file__).with_name("validate_recipe.py"), "--validate-only")
    debug.log_check()
    print(f"NATIVE {a.profile.upper()} + LOCKDEP + PRESSURE: PASS ({iterations} iterations; no observed kernel diagnostics)")


if __name__ == "__main__":
    try:
        main()
    except (OSError, RuntimeError, subprocess.SubprocessError) as exc:
        sys.exit(f"NATIVE STRESS FAILED: {exc}")
