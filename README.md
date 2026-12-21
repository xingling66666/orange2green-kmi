# orange2green LKM — multi-KMI GitHub Actions build

`orange2green` is a Linux kernel module that hooks `vfs_read` with a kretprobe
and rewrites the literal `orange` to `green` in the userspace buffer returned
by `read(2)`.

This repo uses GitHub Actions to build the module against multiple Android GKI
KMI targets with [`feicong/android-kernel-build-action@v2`](https://github.com/feicong/android-kernel-build-action)
(Droid DDK).

## KMI targets

The `build-kmi.yml` workflow builds one `.ko` per KMI target:

- `android13-5.15`
- `android14-5.15`
- `android14-6.1`
- `android15-6.1`
- `android15-6.6`
- `android16-6.6`
- `android16-6.12`
- `android17-6.12`
- `android17-6.18`

For a device whose `uname -r` is `6.1.157-android14-11-...`, use the
`android14-6.1` output (`Image-android14-6.1-aarch64` → `android14-6.1_orange2green.ko`).

All outputs are also collected in `orange2green-kmi-all` with `SHA256SUMS`.

## Module source

- `module/orange2green/orange2green.c` — LKM source
- `module/orange2green/Makefile` — Kbuild entry (`obj-m += orange2green.o`)

## Manual local test (QEMU, Ubuntu 7.3.0-15-generic)

The original QEMU test lives in `dsd/orange2green-lkm` on the workstation; the
module itself is identical.
