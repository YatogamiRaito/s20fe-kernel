<p align="center">
  <img src="../raito-kernel-banner.jpeg" alt="Raito Kernel 1.0.0" width="100%" />
</p>

# Kernel for Galaxy S20 FE Snapdragon (SM-G780G, r8q)

Kernel source of the One UI 9 / Android 17 build for the S20 FE: <https://github.com/YatogamiRaito/s20fe-oneui9>.

Base: Linux **4.19.325-cip137** ([UN1CA](https://github.com/salvogiangri/UN1CA) S20 FE kernel, Samsung SM8250 sources) with many
subsystems brought forward from newer upstream Linux and the Android Common Kernel:
- memory management largely at upstream v5.10, with Multi-Gen LRU, maple tree and per-VMA locking;
- RCU, locking (lockdep, seqlock, percpu-rwsem), timekeeping/timers/vDSO and signal handling at upstream v5.10,
  with the compiler/atomic/KCSAN headers they depend on;
- a large part of the block layer (blk-mq, bio, I/O schedulers, cgroup I/O control), the SCSI core,
  device mapper and the UFS driver brought forward towards upstream v5.10 (work in progress), and EROFS at v5.15;
- a safety net for kernel updates: a panic early in an unconfirmed boot restarts into recovery instead of looping;
- newer Qualcomm driver fixes, such as the GPU (KGSL) ioctl size check and FastRPC buffer overlap handling;
- Rust support and the Rust binder driver, fanotify/inotify, BPF/BTF, UFS blk-mq with the SSG scheduler, and more.

[`BACKPORTS.tsv`](../BACKPORTS.tsv) lists every change on top of the UN1CA kernel base (`596368289cc3`, 4.19.325-cip136) in order:
5305 upstream commits with their upstream commit id, and 496 local changes (`-`), such as adaptations, vendor-driver conversions
and configuration.

## Build

Requirements (Linux x86_64):
- Clang **r547379** from AOSP prebuilts, extracted to `clang-r547379/` in the repository root
  ([android.googlesource.com/platform/prebuilts/clang/host/linux-x86](https://android.googlesource.com/platform/prebuilts/clang/host/linux-x86/))
- Rust **1.100.0** with `rust-src`, plus `bindgen` (`rustup toolchain install 1.100.0 --component rust-src`, `cargo install bindgen-cli`)
- `python3`, `lz4`, `bc`, `flex`, `bison`, `libssl-dev`, `pahole` (dwarves) for BTF

```sh
export PATH="$HOME/.cargo/bin:$PATH" RUSTUP_TOOLCHAIN=1.100.0
./build.sh
```

The script uses `vendor/kona-perf_defconfig` + `vendor/samsung/kona-sec-common.config` + `vendor/samsung/r8q.config` and produces
`out/arch/arm64/boot/Image.gz`, the DTB and `boot.img`. Check that `CONFIG_RUST=y` ended up in `out/.config`: without Rust on `PATH`
Kconfig silently turns Rust off.

The `OS_PATCH_LEVEL` of `boot.img` must match the installed ROM, otherwise keymaster refuses to unlock the data partition.

## License
GPL-2.0, see `COPYING`.
