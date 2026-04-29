# kweave

ARM64 GKI 5.10 内核模块，以 inline hook 方式实现文件/进程/属性隐藏。

目标设备：Xiaomi 23046RP50C，Android 15，GKI 5.10.236，SM8475（骁龙 8+ Gen 1）

---

## 功能

| 功能 | 源文件 |
|------|--------|
| 文件/目录隐藏（getdents64, openat2, faccessat, statx） | `module/kernel/fs_hooks.c` |
| /proc 条目隐藏（m_show, vfs_read） | `module/kernel/proc_hooks.c` |
| 属性伪造（bprm_committed_creds） | `module/kernel/prop_spoof.c` |
| 模块自隐藏（从 modules 链表摘除） | `module/kernel/main.c` |
| userspace 通信（reboot syscall 复用） | `module/kernel/comm.c` |

## 快速开始

见 [module/BUILD.md](module/BUILD.md)。

## 文档

见 [docs/](docs/)。
