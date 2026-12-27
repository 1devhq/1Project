#!/usr/bin/env python3
"""Guest-only native ID24 zswap test with a disposable RAM-backed swap device."""
import gzip
import os
from pathlib import Path
import re
import socket
import stat
import subprocess
import sys

BUILD = Path(__file__).resolve().parents[1] / ".build"
PARAM = Path("/sys/module/id24/parameters")
ZSWAP = Path("/sys/module/zswap/parameters")
DEV = Path("/dev/ram0")


def run(*cmd, capture=False):
    return subprocess.run([str(c) for c in cmd], check=True, timeout=180,
                          text=True, stdout=subprocess.PIPE if capture else None).stdout


def counters():
    return {k: int(v) for k, v in re.findall(r"(\w+)=(\d+)", (PARAM / "stats").read_text())}


def main():
    if os.geteuid() or socket.gethostname() != "virtme-ng":
        raise RuntimeError("run only as root in the disposable virtme-ng VM")
    if not re.search(r"-id24-(native|kasan|kcsan)$", os.uname().release):
        raise RuntimeError("not the dedicated 1Project VM kernel")
    if "ro" not in run("findmnt", "-n", "-o", "OPTIONS", "/", capture=True).strip().split(","):
        raise RuntimeError("guest host filesystem must be read-only")
    with gzip.open("/proc/config.gz", "rt") as f:
        config = set(f.read().splitlines())
    for key in ("ZSWAP", "ZSWAP_DEFAULT_ON", "ZSWAP_COMPRESSOR_DEFAULT_ID24", "CRYPTO_ID24", "BLK_DEV_RAM"):
        if f"CONFIG_{key}=y" not in config:
            raise RuntimeError(f"missing native config {key}")
    if (ZSWAP / "compressor").read_text().strip() != "id24" or (ZSWAP / "enabled").read_text().strip() != "Y":
        raise RuntimeError("ID24 must be the active default zswap compressor")
    if (PARAM / "profile").read_text().strip() != "Y":
        raise RuntimeError("boot with id24.profile=1 for coverage counters")
    if len(Path("/proc/swaps").read_text().splitlines()) != 1:
        raise RuntimeError("expected a fresh guest with no active swap")
    info = DEV.stat()
    if not stat.S_ISBLK(info.st_mode) or os.major(info.st_rdev) != 1 or os.minor(info.st_rdev) != 0:
        raise RuntimeError("test requires guest RAM block device /dev/ram0, major 1 minor 0")
    if int(Path("/sys/block/ram0/size").read_text()) < 262144:
        raise RuntimeError("RAM device too small")
    if not (BUILD / "id24_native_test").is_file():
        raise RuntimeError("missing host-built native test")
    # No disk partition or host block device is touched.
    baseline = counters()
    run("mkswap", DEV)
    run("swapon", DEV)
    try:
        for kind, required in enumerate((("affine_encoded", "affine_decoded"),
                                         ("lz4_encoded", "lz4_decoded"),
                                         ("incompressible",))):
            before = counters()
            run(BUILD / "id24_native_test", kind)
            after = counters()
            print("codec deltas", {k: after[k]-before.get(k, 0) for k in after}, flush=True)
            if not all(after.get(k, 0) > before.get(k, 0) for k in required):
                raise RuntimeError(f"native pageout did not exercise expected codec path {required}")
        print("native ID24 coverage", {k: v-baseline.get(k, 0) for k, v in counters().items()}, flush=True)
    finally:
        run("swapoff", DEV)
    log = run("dmesg", "--color=never", capture=True)
    if re.search(r"BUG:|Oops:|WARNING:|kernel panic|Decompression error from zswap", log, re.I):
        print(log)
        raise RuntimeError("kernel diagnostics found; inspect attribution")
    print("NATIVE ID24: PASS (ordinary anonymous memory, exact readback, all paths exercised)")


if __name__ == "__main__":
    try:
        main()
    except (OSError, RuntimeError, subprocess.SubprocessError) as e:
        sys.exit(f"VALIDATION FAILED: {e}")
