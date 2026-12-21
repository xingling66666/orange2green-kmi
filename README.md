# orange2green

把 Android `verified_boot_state: orange` 改成 `green` 的内核模块（LKM）+ Magisk / KernelSU 模块。

`orange2green` 替换内核 `sys_call_table[__NR_read]` 的入口：先调用原来的 `__arm64_sys_read`，再检查它写进用户缓冲区的数据，遇到字面量 `orange` 就地改成 `green`（6 字节 → 5 字节，并同步修正返回值）。只改这一次 `read()` 返回的数据，不改磁盘上的文件，也不改文件内容。

## 特性

- 从内核 syscall 层拦截 read 的返回（替换 `sys_call_table[__NR_read]`，在普通 syscall 上下文运行），不依赖 Java 层 hook
- 只作用于目标进程：`target_comm` 默认 `chunqiu`（匹配 `com.chunqiunativecheck` 的 comm），其它进程的 read 直接跳过
- 改完入口后 `copy_from_user`/`copy_to_user`/`kmalloc(GFP_KERNEL)` 都在普通进程上下文，不会像 kretprobe 原子上下文那样 oops
- 多 KMI：GitHub Actions 一次构建 8 个 GKI KMI 的 `.ko`
- 附带 Magisk / KernelSU 模块：开机自动按 `uname -r` 选 KMI 并 `insmod`

## 安装（Magisk / KernelSU）

1. 到 [Releases](https://github.com/xingling66666/orange2green-kmi/releases/latest) 下载 `orange2green-magisk-v1.4.0.zip`
2. Magisk app → 模块 → 从本地安装 → 选这个 zip → 重启（KernelSU 的模块管理同样可用）
   或：`su -c 'magisk --install-module /sdcard/orange2green-magisk-v1.4.0.zip'`
3. 重启后确认：

```sh
su -c 'grep orange2green /proc/modules'
su -c 'tail -5 /data/adb/orange2green.log'
```

日志：`/data/adb/orange2green.log`（记录 `kver=... candidates=... insmod ... rc=...`）。

### 手动 insmod

不用 Magisk 时，直接加载对应 KMI 的 `.ko`：

```sh
insmod android14-6.1_orange2green.ko target_comm=chunqiu
```

例如 `uname -r` 为 `6.1.157-android14-11-g14047afecd8b-ab16012876` 的设备用 `android14-6.1_orange2green.ko`。

### KMI 对照

| uname -r | 用哪个 KMI |
|---|---|
| `5.15.*android13*` | `android13-5.15` |
| `5.15.*` | `android14-5.15` |
| `6.1.*` | `android14-6.1`（也带 `android15-6.1` 兜底） |
| `6.6.*` | `android15-6.6` / `android16-6.6` |
| `6.12.*` | `android16-6.12` |
| `6.18.*` | `android17-6.18` |

### 模块参数

| 参数 | 默认 | 说明 |
|---|---|---|
| `target_comm` | `chunqiu` | 只处理 comm 包含该字符串的进程的 read；设为空（`target_comm=`）则对所有进程生效（不安全，会改到系统里其他 `orange` 文本） |

## 仓库结构

```
module/orange2green/
├── orange2green.c        # LKM 源码
└── Makefile              # Kbuild：obj-m += orange2green.o
.github/workflows/build-kmi.yml   # GitHub Actions：8 个 KMI 矩阵构建
```

## 构建

> v1.4.0 起改用 [Ylarod/ddk-min](https://github.com/Ylarod/ddk) 镜像（与设备同款 clang：6.1 为 clang-r487747c / 17.0.2，`CONFIG_CFI_CLANG=y`、`CONFIG_LTO_NONE=y`，编译带 `-fsanitize=kcfi`），修复了 v1.3.0 因 NDK clang 14 不支持 kcfi 导致模块无 KCFI 元数据、insmod 时触发 CFI failure panic 的问题。


`.github/workflows/build-kmi.yml` 用
[feicong/android-kernel-build-action@v2](https://github.com/feicong/android-kernel-build-action)
（Droid DDK）为 8 个 KMI 各构建一个 `.ko`：

`android13-5.15`、`android14-5.15`、`android14-6.1`、`android15-6.1`、`android15-6.6`、`android16-6.6`、`android16-6.12`、`android17-6.18`

产物：`Image-<KMI>-aarch64`（内含 `<KMI>_orange2green.ko`），汇总在 `orange2green-kmi-all`（带 `SHA256SUMS`）。

本地测试用的 QEMU 环境：Ubuntu 7.3.0-15-generic arm64，`insmod` 前后 `/reader /state.txt` 分别读到 `verified_boot_state: orange` → `verified_boot_state: green`，结果为 `TEST-PASS`。

## 限制

- 只拦 `read(2)` 这个 syscall 的返回；`pread64`/`readv`/`mmap` 不走这个入口
- `target_comm` 要能匹配到做检查的进程的 comm（Android 上 comm 最多 15 字符，`com.chunqiunativecheck` 截成 `com.chunqiunati`，含 `chunqiu`）
- 仅用于学习研究和自己设备的测试
