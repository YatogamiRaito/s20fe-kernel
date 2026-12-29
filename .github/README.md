<p align="center">
  <img src="../raito-kernel-banner.jpeg" alt="Raito Kernel 1.0.0" width="100%" />
</p>

# Kernel for Galaxy S20 FE Snapdragon (SM-G780G, SM-G781B, SM-G7810 and SM-G781N, r8q)

Kernel source of the One UI 9 / Android 17 build for the S20 FE: <https://github.com/YatogamiRaito/s20fe-oneui9>.
Telegram group of the project: [t.me/raitoproject](https://t.me/raitoproject)

Base: Linux **4.19.325-cip137** ([UN1CA](https://github.com/salvogiangri/UN1CA) S20 FE kernel, Samsung SM8250 sources) with many
subsystems brought forward from newer upstream Linux and the Android Common Kernel:
- memory management brought forward towards upstream v5.15, with Multi-Gen LRU, maple tree and per-VMA locking;
- networking brought forward towards upstream v5.15: the core, IPv4 and IPv6, TCP, netfilter and XDP;
- the VFS, proc, kernfs, epoll, ext4, jbd2, fuse and overlayfs brought forward towards upstream v5.15, and F2FS with newer fixes and
  its atomic write rework;
- upstream scheduler changes in load balancing, wakeup path, PELT, util_est and schedutil, and BPF with newer verifier, map
  and XDP code;
- RCU, locking (lockdep, seqlock, percpu-rwsem), interrupts, timekeeping/timers/vDSO and signal handling at upstream v5.15,
  with the compiler/atomic/KCSAN headers they depend on;
- a large part of the block layer (blk-mq, bio, I/O schedulers, cgroup I/O control), the SCSI core,
  device mapper and the UFS driver brought forward towards upstream v5.15 (work in progress), and EROFS at v5.15;
- BakaSU v1.0.0 (UAPI 7; formerly ReSukiSU, a KernelSU fork) built in, with SuSFS 2.4.0 (hiding root from chosen apps, used through the
  SuSFS module); it accepts only the manager app bundled with the ROM;
- the VFS and exec code SuSFS hooks into brought forward: directory reading (v5.8), path lookup (v5.12), `bprm_execve`
  (v5.9) and `statx` with mount ids (up to v6.8);
- NoMount ([maxsteeel/nomount](https://github.com/maxsteeel/nomount)): path redirection and virtual files for systemless
  modifications without mounting filesystems, ported to this kernel by Shiroyura (pull request #2);
- a safety net for kernel updates: a panic early in an unconfirmed boot restarts into recovery instead of looping;
- built for the SM8250 CPU (ARMv8.2) with CRC32/CRC32C in hardware (backported from v4.20);
- GPU levels at 670 and 750 MHz on the faster speed bins (stock voltages, no undervolting);
- the Samsung LSI NFC and eSE drivers of the 5G models, and the Melfas touchscreen driver of the SM-G781N, so one kernel
  serves the SM-G780G, SM-G781B, SM-G7810 and SM-G781N. The last two have not been tested on a phone yet;
- newer Qualcomm driver fixes, such as the GPU (KGSL) ioctl size check and FastRPC buffer overlap handling;
- Rust support and the Rust binder driver, the only binder driver in this kernel (the C driver is removed), fanotify/inotify,
  BPF/BTF, UFS blk-mq with the SSG scheduler, and more.

[`BACKPORTS.tsv`](../BACKPORTS.tsv) lists every change on top of the UN1CA kernel base (`596368289cc3`, 4.19.325-cip136) in order:
16118 upstream commits with their upstream commit id, and 851 local changes (`-`), such as adaptations, vendor-driver conversions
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
