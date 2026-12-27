#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
profile=${1:-}
case "$profile" in kasan|kcsan|native) ;; *) echo "Usage: bash $0 kasan|kcsan|native [--build-only]" >&2; exit 2;; esac
case "${2:-}" in ""|--build-only) ;; *) exit 2;; esac
if (( EUID == 0 )); then echo "Build as your normal host user, not root." >&2; exit 2; fi
root=$(cd "$(dirname "$0")/../.." && pwd)
[[ -f "$root/Kconfig" && -x "$root/scripts/config" ]] || { echo "Run from a full 1Project kernel checkout." >&2; exit 2; }
out="${ID24_DEBUG_DIR:-$HOME/.cache/oneproject-debug}/$profile"
mkdir -p "$out"
out=$(realpath "$out")
[[ "$out" != "$root" ]] || exit 2
jobs=${JOBS:-8}
[[ "$jobs" =~ ^[1-9][0-9]*$ ]] || exit 2
for tool in make clang ld.lld llvm-nm vng flex bison bc; do
    command -v "$tool" >/dev/null || { echo "Missing build tool: $tool" >&2; exit 2; }
done
# A clean minimal x86 kernel, not the installed host config. All guest
# transport devices required for virtme-ng are built in.
kmake=(make -C "$root" O="$out" ARCH=x86 LLVM=1 LOCALVERSION=)
"${kmake[@]}" x86_64_defconfig
cfg=("$root/scripts/config" --file "$out/.config")
common=(MODULES MODULE_UNLOAD DEBUG_KERNEL DEBUG_FS IKCONFIG IKCONFIG_PROC
    KALLSYMS KALLSYMS_ALL STACKTRACE PROVE_LOCKING DEBUG_LOCK_ALLOC
    DEBUG_ATOMIC_SLEEP DEBUG_LIST DEBUG_VM
    CGROUPS MEMCG PSI PROC_FS SYSFS TMPFS DEVTMPFS DEVTMPFS_MOUNT
    BLK_DEV_INITRD RD_GZIP RD_XZ RD_ZSTD BINFMT_ELF BINFMT_SCRIPT
    PCI VIRTIO VIRTIO_PCI VIRTIO_MMIO VIRTIO_MMIO_CMDLINE_DEVICES
    VIRTIO_CONSOLE VIRTIO_BLK VIRTIO_NET SCSI BLK_DEV_SD SCSI_VIRTIO
    FUSE_FS VIRTIO_FS NET_9P NET_9P_VIRTIO 9P_FS
    VSOCKETS VIRTIO_VSOCKETS SERIAL_8250 SERIAL_8250_CONSOLE
    SWAP ZSWAP ZSWAP_DEFAULT_ON ZSWAP_COMPRESSOR_DEFAULT_ID24 CRYPTO_ID24 BLK_DEV_RAM
    ONEPROJECT_ID24_NATIVE)
for sym in "${common[@]}"; do "${cfg[@]}" --enable "$sym"; done
for compressor in DEFLATE LZO 842 LZ4 LZ4HC ZSTD; do
    "${cfg[@]}" --disable "ZSWAP_COMPRESSOR_DEFAULT_$compressor"
done
"${cfg[@]}" --enable ZSWAP_COMPRESSOR_DEFAULT_ID24
"${cfg[@]}" --set-val BLK_DEV_RAM_COUNT 1 --set-val BLK_DEV_RAM_SIZE 262144
"${cfg[@]}" --disable LOCALVERSION_AUTO --set-str LOCALVERSION "-id24-$profile"
"${cfg[@]}" --disable KASAN --disable KCSAN --disable DEBUG_KMEMLEAK
if [[ "$profile" == kasan ]]; then
    "${cfg[@]}" --enable KASAN --enable KASAN_GENERIC --enable KASAN_OUTLINE \
        --enable DEBUG_KMEMLEAK --disable DEBUG_KMEMLEAK_DEFAULT_OFF
    required=(KASAN KASAN_GENERIC DEBUG_KMEMLEAK)
elif [[ "$profile" == kcsan ]]; then
    "${cfg[@]}" --enable KCSAN --enable KCSAN_STRICT
    required=(KCSAN KCSAN_STRICT)
else
    "${cfg[@]}" --disable PROVE_LOCKING --disable DEBUG_LOCK_ALLOC \
        --disable LOCKDEP --disable DEBUG_ATOMIC_SLEEP --disable DEBUG_LIST --disable DEBUG_VM
    required=()
fi
"${kmake[@]}" olddefconfig
if [[ "$profile" != native ]]; then required+=(PROVE_LOCKING LOCKDEP); fi
for sym in "${required[@]}" MODULES MODULE_UNLOAD IKCONFIG_PROC \
    DEBUG_FS MEMCG PSI VIRTIO_FS 9P_FS VIRTIO_MMIO VIRTIO_PCI \
    ZSWAP ZSWAP_DEFAULT_ON ZSWAP_COMPRESSOR_DEFAULT_ID24 CRYPTO_ID24 BLK_DEV_RAM ONEPROJECT_ID24_NATIVE; do
    grep -qx "CONFIG_$sym=y" "$out/.config" || { echo "Required config unavailable: $sym" >&2; exit 1; }
done
"${kmake[@]}" -j"$jobs" bzImage modules
# Keep sanitizer-specific module objects out of the regular module build.
mkdir -p "$out/id24/kernel" "$out/id24/include"
cp "$root/oneproject/kernel/"{Makefile,oneproject_memory.c} "$out/id24/kernel/"
cp "$root/oneproject/include/"*.h "$out/id24/include/"
"${kmake[@]}" M="$out/id24/kernel" -j"$jobs" modules
# Confirm the driver itself was instrumented, not only the guest kernel.
if [[ "$profile" != native ]]; then
    symbols=$(llvm-nm -u "$out/id24/kernel/oneproject_memory.ko")
    prefix=__asan_
    if [[ "$profile" == kcsan ]]; then prefix=__tsan_; fi
    grep -q "$prefix" <<<"$symbols" || { echo "Module sanitizer symbols absent: $prefix" >&2; exit 1; }
fi
make -C "$root/oneproject" test test-id24-codec .build/kernel_debug_stress .build/id24_native_test .build/id24_recipe_test .build/libid24_sysbench.so
echo "Guest command (run inside the VM):"
echo "sudo python3 oneproject/bench/validate_recipe.py"
echo "sudo python3 oneproject/bench/validate_native.py (separate zswap feature)"
if [[ "$profile" != native ]]; then
    printf 'sudo python3 oneproject/bench/validate_debug.py --profile %q --module %q\n' \
        "$profile" "$out/id24/kernel/oneproject_memory.ko"
fi
if [[ "${2:-}" == --build-only ]]; then exit 0; fi
cd "$root"
args="log_buf_len=16M panic_on_warn=0 oops=panic panic=0 id24.profile=1 id24_native.profile=1"
if [[ "$profile" == kasan ]]; then args+=" kasan_multi_shot kmemleak=on"; fi
# No host filesystem writes, bootloader changes, device passthrough or module install.
exec vng -r "$out" --cpus 8 --memory 8G --cwd "$root" --append "$args"
