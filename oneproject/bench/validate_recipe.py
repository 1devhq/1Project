#!/usr/bin/env python3
"""Run native recipe correctness and real Sysbench A/B in the guest."""
import argparse
import ctypes
import gzip
import os
from pathlib import Path
import re
import socket
import statistics
import struct
import subprocess
import sys
import time

ROOT = Path(__file__).resolve().parents[2]
BUILD = ROOT / "oneproject/.build"
STATS = Path("/sys/module/id24_native/parameters/stats")


def run(*cmd, quiet=False):
    p = subprocess.run([str(x) for x in cmd], cwd=ROOT, check=True, text=True,
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=240)
    if not quiet:
        print(p.stdout, end="", flush=True)
    return p.stdout


def stats():
    return {k: int(v) for k, v in re.findall(r"(\w+)=(\d+)", STATS.read_text())}


def external_app(trials):
    """Real GNU dd, unmodified, consuming seekable stdin through normal read."""
    lib = ctypes.CDLL(str(BUILD / "libid24_sysbench.so"))
    create = lib.id24_bench_open_input
    create.argtypes = (ctypes.c_uint, ctypes.c_uint64, ctypes.c_uint)
    create.restype = ctypes.c_int
    count, start, reads = (128 << 20)//8, 1000003, 64
    expected = b"".join(struct.pack("=Q", 123+37*i) for i in range(start, start+reads))
    times = {"eager": [], "native": []}
    for trial in range(trials):
        for mode in (("eager", "native") if trial % 2 == 0 else ("native", "eager")):
            before = stats()
            tick = time.perf_counter()
            fd = create(int(mode == "native"), count, 0)
            if fd < 0:
                raise OSError(-fd, os.strerror(-fd))
            try:
                result = subprocess.run(["dd", "bs=8", f"skip={start}", f"count={reads}", "status=none"],
                                        stdin=fd, capture_output=True, check=True, timeout=30)
            finally:
                os.close(fd)
            times[mode].append((time.perf_counter()-tick)*1000)
            if result.stdout != expected:
                raise RuntimeError("external dd returned incorrect bytes")
            after = stats()
            if after["reserved_bytes"] or after["generated_pages"] != before["generated_pages"]:
                raise RuntimeError("external short reads materialized recipe pages or leaked objects")
    x, y = (statistics.median(times[k]) for k in ("eager", "native"))
    print(f"UNMODIFIED DD: PASS eager={x:.3f} ms native={y:.3f} ms speedup={x/y:.2f}x (includes input creation and child launch)")
    return x > y


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--events", type=int, default=5)
    ap.add_argument("--trials", type=int, default=3)
    ap.add_argument("--validate-only", action="store_true")
    a = ap.parse_args()
    if not 1 <= a.events <= 100 or not 1 <= a.trials <= 20:
        ap.error("events 1–100, trials 1–20")
    if os.geteuid() or socket.gethostname() != "virtme-ng":
        raise RuntimeError("run only as root inside the disposable virtme-ng guest")
    if not re.search(r"-id24-(native|kasan|kcsan)$", os.uname().release):
        raise RuntimeError("boot the new native 1Project kernel first")
    if "ro" not in run("findmnt", "-n", "-o", "OPTIONS", "/").strip().split(","):
        raise RuntimeError("guest host filesystem must be read-only")
    with gzip.open("/proc/config.gz", "rt") as f:
        if "CONFIG_ONEPROJECT_ID24_NATIVE=y" not in f.read().splitlines():
            raise RuntimeError("native recipe engine is not built into this kernel")
    if stats()["reserved_bytes"]:
        raise RuntimeError("start with no live ID24 recipe objects")
    before = stats()
    run(BUILD / "id24_recipe_test")
    after = stats()
    if after["reserved_bytes"] or after["generated_pages"] <= before["generated_pages"]:
        raise RuntimeError(f"missing generation or leaked reservation: {after}")
    print("NATIVE RECIPE INTEGRATION: PASS", flush=True)
    if a.validate_only:
        return
    app_win = external_app(a.trials)
    cases = ((128, "sequential", 0), (128, "random", 0),
             (128, "sequential", 16), (128, "random", 16))
    results = {}
    for size, pattern, rounds in cases:
        vals = {mode: [] for mode in ("eager", "native", "direct", "gather")}
        for trial in range(a.trials):
            order = ("eager", "native", "direct", "gather") if trial % 2 == 0 else ("gather", "direct", "native", "eager")
            for mode in order:
                before = stats()
                out = run("sysbench", "oneproject/bench/id24_sysbench.lua", "--threads=1",
                          f"--events={a.events}", "--time=0", f"--id24-mode={mode}",
                          f"--id24-mib={size}", f"--id24-rounds={rounds}",
                          f"--id24-pattern={pattern}", "run")
                m = re.search(r"ID24 mode=.*?total=([0-9.]+) ms checksum=PASS", out)
                if not m:
                    raise RuntimeError("missing successful Sysbench event summary")
                vals[mode].append(float(m.group(1)))
                after = stats()
                if after["reserved_bytes"]:
                    raise RuntimeError("recipe reservation leaked after Sysbench")
                if mode == "gather" and after["generated_pages"] != before["generated_pages"]:
                    raise RuntimeError("gather unexpectedly generated page-cache pages")
        results[(size, pattern, rounds)] = {k: statistics.median(v) for k, v in vals.items()}
    print("Median per-event total ms (creation + reads + cleanup), no swap required")
    for case, x in results.items():
        print(case, " ".join(f"{k}={v:.3f}" for k, v in x.items()),
              f"eager/native={x['eager']/x['native']:.2f}x eager/gather={x['eager']/x['gather']:.2f}x")
    random_win = all(x["gather"] < x["eager"] and x["gather"] < x["native"]
                     for (_, pattern, _), x in results.items() if pattern == "random")
    print("RANDOM GATHER vs EAGER & NATIVE MMAP:", "PASS" if random_win else "NOT FASTER")
    print("UNMODIFIED DD PERFORMANCE:", "PASS" if app_win else "NOT FASTER")
    dmesg = run("dmesg", "--color=never", quiet=True)
    if re.search(r"BUG:|Oops:|WARNING:|kernel panic", dmesg, re.I):
        print(dmesg, flush=True)
        raise RuntimeError("kernel diagnostics found; inspect attribution")
    print("SYSBENCH NATIVE RECIPE MATRIX: PASS (correctness, not speed guarantee)")


if __name__ == "__main__":
    try:
        main()
    except (OSError, RuntimeError, subprocess.SubprocessError) as e:
        if isinstance(e, subprocess.CalledProcessError):
            print(e.stdout or "")
        sys.exit(f"VALIDATION FAILED: {e}")
