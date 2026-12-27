#!/usr/bin/env python3
"""ID24 sanitizer/Lockdep and bounded cgroup pressure suite, guest only."""
import argparse
from contextlib import contextmanager
import gzip
import os
from pathlib import Path
import re
import select
import socket
import subprocess
import sys
import time
import uuid

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / ".build"
SYS = Path("/sys/module/oneproject_memory")
DEBUG = Path("/sys/kernel/debug")
CGROOT = Path("/sys/fs/cgroup")
MIB = 1024 * 1024
MODES = {
    "legacy": ["adaptive=0", "batch_pages=1"],
    "adaptive": ["adaptive=1", "batch_pages=8"],
    "prepop": ["adaptive=1", "batch_pages=8", "prepopulate=1"],
    "failure": ["adaptive=1", "prepopulate=1", "prepopulate_fail_after=3"],
}
BAD_LOG = re.compile(
    r"BUG:|Oops:|kernel panic|WARNING:|KASAN:.*(?:invalid|out-of-bounds)|KCSAN:.*data-race|UBSAN:|"
    r"use-after-free|double.free|memory corruption|possible circular locking|"
    r"possible recursive locking|sleeping function called|scheduling while atomic|"
    r"soft lockup|hard LOCKUP|rcu.*stall|refcount_t:|"
    r"Out of memory:|oom-kill:|page allocation failure", re.I
)
MARKER = "ID24-debug-" + uuid.uuid4().hex


def run(*cmd, capture=False, timeout=240):
    p = subprocess.run([str(x) for x in cmd], check=True, text=True,
                       stdout=subprocess.PIPE if capture else None,
                       stderr=subprocess.STDOUT if capture else None,
                       timeout=timeout)
    return p.stdout or ""


def guard(profile):
    if os.geteuid() or socket.gethostname() != "virtme-ng":
        raise RuntimeError("root inside the disposable virtme-ng guest only")
    if not os.uname().release.endswith("-id24-" + profile):
        raise RuntimeError("not the matching dedicated ID24 debug kernel")
    if "ro" not in run("findmnt", "-n", "-o", "OPTIONS", "/", capture=True).strip().split(","):
        raise RuntimeError("guest root must be read-only")
    with gzip.open("/proc/config.gz", "rt") as f:
        config = set(f.read().splitlines())
    required = {"PROVE_LOCKING", "LOCKDEP", "MEMCG", "PSI", "DEBUG_FS"}
    required |= {"KASAN", "KASAN_GENERIC", "DEBUG_KMEMLEAK"} if profile == "kasan" else {"KCSAN", "KCSAN_STRICT"}
    missing = [s for s in sorted(required) if f"CONFIG_{s}=y" not in config]
    other = "KCSAN" if profile == "kasan" else "KASAN"
    if missing or f"CONFIG_{other}=y" in config:
        raise RuntimeError(f"unexpected kernel config, missing={missing}")
    if not Path("/proc/lockdep_stats").is_file():
        raise RuntimeError("Lockdep runtime interface missing")
    if not os.path.ismount(DEBUG):
        run("mount", "-t", "debugfs", "debugfs", DEBUG)
    if profile == "kcsan":
        (DEBUG / "kcsan").write_text("on\n")
        print((DEBUG / "kcsan").read_text(), flush=True)
    if profile == "kasan" and not (DEBUG / "kmemleak").is_file():
        raise RuntimeError("kmemleak runtime interface missing")
    if SYS.exists():
        raise RuntimeError("module already loaded; start a fresh VM")
    print("CONFIG/RUNTIME GATE: PASS", flush=True)


def log_check(require_marker=True):
    log = run("dmesg", "--color=never", capture=True)
    if require_marker and MARKER not in log:
        raise RuntimeError("test start marker lost; kernel log coverage incomplete")
    bad = [line for line in log.splitlines() if BAD_LOG.search(line)]
    if bad:
        print(log, flush=True)
        raise RuntimeError("kernel diagnostics detected; inspect full log, attribution not assumed")
    stats = Path("/proc/lockdep_stats").read_text()
    disabled = re.search(r"debug_locks\s*:\s*0\b", stats)
    if disabled:
        raise RuntimeError("Lockdep disabled itself")
    tainted = int(Path("/proc/sys/kernel/tainted").read_text())
    # Expected O/E flags (out-of-tree/unsigned) are not failures.
    # W/D flags (warning/oops) are, even if the log wrapped.
    if tainted & ((1 << 7) | (1 << 9)):
        raise RuntimeError(f"kernel warning/oops taint: {tainted}")


def released():
    stats = (SYS / "parameters/profile_stats").read_text()
    if not re.search(r"\breserved_bytes=0\b", stats):
        raise RuntimeError("reservation leak:\n" + stats)


@contextmanager
def loaded(module, mode, profile=False):
    run("insmod", module, *MODES[mode], f"profile={int(profile)}")
    try:
        yield
        released()
    finally:
        run("rmmod", "oneproject_memory")
        if SYS.exists():
            raise RuntimeError("module failed to unload")
    log_check()


def tests(module):
    for mode in ("legacy", "adaptive", "prepop"):
        with loaded(module, mode):
            run(BUILD / "kernel_v5_test")
        print("INTEGRATION", mode, "PASS", flush=True)
    with loaded(module, "failure", profile=True):
        run(BUILD / "kernel_v5_test", "--prepop-failure")
        stats = (SYS / "parameters/profile_stats").read_text()
        if not re.search(r"\bprepop_pages=49\b", stats) or not re.search(r"\bprepop_mappings=1\b", stats):
            raise RuntimeError("failure injection coverage mismatch")
    print("FAILURE INJECTION: PASS", flush=True)


def event_counts(cg):
    return {k: int(v) for k, v in (line.split() for line in (cg / "memory.events").read_text().splitlines())}


def enter(cg, *cmd, **kwargs):
    # Shell moves itself before exec; parent runner stays outside pressure cgroup.
    return subprocess.Popen(["sh", "-c", 'echo $$ > "$1/cgroup.procs" || exit 1; shift; exec "$@"',
                             "id24-cgroup", str(cg), *map(str, cmd)], **kwargs)


def stop(p):
    if p.poll() is None:
        p.terminate()
        try:
            p.wait(timeout=10)
        except subprocess.TimeoutExpired:
            p.kill()
            p.wait()


@contextmanager
def pressure_group():
    if not os.path.ismount(CGROOT):
        run("mount", "-t", "cgroup2", "none", CGROOT)
    if "memory" not in (CGROOT / "cgroup.controllers").read_text().split():
        raise RuntimeError("cgroup v2 memory controller unavailable")
    subtree = CGROOT / "cgroup.subtree_control"
    if "memory" not in subtree.read_text().split():
        subtree.write_text("+memory\n")
    cg = CGROOT / ("id24-" + uuid.uuid4().hex)
    cg.mkdir()
    ballast = None
    try:
        (cg / "memory.max").write_text(str(768*MIB))
        if (cg / "memory.swap.max").exists():
            (cg / "memory.swap.max").write_text("0")
        # Fault 384 MiB into anonymous RAM BEFORE setting memory.high.
        # Never target host RAM or perform an unbounded allocation.
        script = ("import mmap,os,time; "
                  "m=mmap.mmap(-1,384*1024*1024); "
                  "p=os.sysconf('SC_PAGE_SIZE'); "
                  "exec('for i in range(0,len(m),p): m[i]=1'); "
                  "print('READY',flush=True); time.sleep(86400)")
        ballast = enter(cg, sys.executable, "-u", "-c", script,
                        stdout=subprocess.PIPE, text=True)
        ready, _, _ = select.select([ballast.stdout], [], [], 180)
        if not ready or ballast.stdout.readline().strip() != "READY":
            raise RuntimeError("pressure ballast failed to become ready")
        if int((cg / "memory.current").read_text()) < 350*MIB:
            raise RuntimeError("ballast pages were not charged to the cgroup")
        # Avoid synchronous reclaim from the controller writer itself.
        fd = os.open(cg / "memory.high", os.O_WRONLY | os.O_NONBLOCK)
        try:
            os.write(fd, str(352*MIB).encode())
        finally:
            os.close(fd)
        yield cg, ballast
    finally:
        if ballast is not None:
            stop(ballast)
        # Defensive cleanup of any remaining descendants in this private guest cgroup.
        if (cg / "cgroup.kill").exists():
            (cg / "cgroup.kill").write_text("1")
        for _ in range(50):
            try:
                cg.rmdir()
                break
            except OSError:
                time.sleep(0.1)
        else:
            raise RuntimeError("pressure cgroup did not drain")


def pressure(module, seconds, workers):
    for mode in ("adaptive", "prepop"):
        with loaded(module, mode), pressure_group() as (cg, ballast):
            before = event_counts(cg)
            deadline = time.monotonic() + seconds
            batches = 0
            while time.monotonic() < deadline:
                children = []
                try:
                    for i in range(workers):
                        children.append(enter(cg, BUILD / "kernel_debug_stress",
                                              1 + batches*workers+i))
                    for p in children:
                        if p.wait(timeout=240):
                            raise RuntimeError(f"pressure worker failed: {p.returncode}")
                finally:
                    for p in children:
                        stop(p)
                if ballast.poll() is not None:
                    raise RuntimeError("memory pressure ballast exited")
                released()
                log_check()
                batches += 1
                if batches == 1 or batches % 10 == 0:
                    print(f"PRESSURE {mode} batches={batches} events={event_counts(cg)}", flush=True)
            after = event_counts(cg)
            print((cg / "memory.pressure").read_text(), flush=True)
            if after["high"] <= before["high"]:
                raise RuntimeError("pressure was not observed (memory.high never exceeded)")
            if any(after.get(k, 0) for k in ("oom", "oom_kill", "oom_group_kill")):
                raise RuntimeError("unexpected cgroup OOM")
            print(f"PRESSURE {mode}: PASS ({batches} batches; high events={after['high']-before['high']})", flush=True)


def scan_leaks():
    f = DEBUG / "kmemleak"
    # The detector ignores young objects; wait after teardown, then scan twice.
    for _ in range(2):
        time.sleep(6)
        f.write_text("scan\n")
        report = f.read_text().strip()
        if report:
            print(report, flush=True)
            raise RuntimeError("kmemleak suspects found; inspect allocation backtraces")
    print("KMEMLEAK: no reported suspects", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--profile", required=True, choices=("kasan", "kcsan"))
    parser.add_argument("--module", required=True, type=Path)
    parser.add_argument("--cycles", type=int, default=100)
    parser.add_argument("--pressure-seconds", type=int, default=900, help="seconds per mode")
    parser.add_argument("--workers", type=int, default=4)
    a = parser.parse_args()
    if not 1 <= a.cycles <= 1000 or not 10 <= a.pressure_seconds <= 14400 or not 1 <= a.workers <= 8:
        parser.error("cycles 1–1000, pressure seconds 10–14400, workers 1–8")
    guard(a.profile)
    for p in (a.module, BUILD / "kernel_v5_test", BUILD / "kernel_debug_stress"):
        if not p.is_file():
            raise RuntimeError(f"missing build product: {p}")
    log_check(require_marker=False)
    Path("/dev/kmsg").write_text("<6>" + MARKER + "\n")
    if a.profile == "kasan":
        scan_leaks()  # Baseline: do not silently discard existing suspects.
    tests(a.module)
    for i in range(a.cycles):
        mode = ("legacy", "adaptive", "prepop")[i % 3]
        with loaded(a.module, mode):
            run(BUILD / "kernel_v5_test")
        print(f"CYCLE {i+1}/{a.cycles} {mode}: PASS", flush=True)
    pressure(a.module, a.pressure_seconds, a.workers)
    if a.profile == "kasan":
        scan_leaks()
    else:
        print((DEBUG / "kcsan").read_text(), flush=True)
    log_check()
    print(f"ID24 {a.profile.upper()} + LOCKDEP + PRESSURE: PASS (configured workload only)", flush=True)


if __name__ == "__main__":
    try:
        main()
    except (RuntimeError, OSError, subprocess.SubprocessError) as e:
        sys.exit(f"VALIDATION FAILED: {e}")
