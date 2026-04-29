# 项目转接说明

**日期**：2026-04-20  
**目标设备**：Xiaomi 23046RP50C，Android 15，GKI 5.10.236，SM8475（骁龙 8+ Gen 1）

---

## 一、项目概述

本项目是一个 Android GKI 5.10 内核模块（`kweave.ko`），以 inline hook 方式拦截若干内核函数，实现：

| 功能 | 关键文件 |
|------|---------|
| 文件/目录隐藏（getdents64, openat2, faccessat, statx） | `kernel/fs_hooks.c` |
| /proc 条目隐藏（m_show, vfs_read） | `kernel/proc_hooks.c` |
| 属性伪造（bprm_committed_creds） | `kernel/prop_spoof.c` |
| 模块自隐藏（从 modules 链表摘除） | `kernel/main.c` |
| userspace 通信（reboot syscall 复用） | `kernel/comm.c` |
| 符号解析 | `kernel/sym_resolver.c` |
| UID 白名单 | `kernel/uid_table.c` |

---

## 二、构建方式

```bash
# 在 Windows 宿主机，从 F:/strange_env/core 目录执行
docker run --rm -v "F:/strange_env/core:/build/module" <编译镜像> make

# 推送到设备（注意路径双斜杠）
adb push kweave.ko //data/local/tmp/kweave.ko
adb shell su -c "insmod /data/local/tmp/kweave.ko"
```

编译环境：`module/Dockerfile` + `module/docker-entrypoint.sh`，Makefile 在 `module/Makefile`。

---

## 三、Inline Hook 引擎设计（`kernel/hook_engine.c`）

### 3.1 Patch 布局

**无 BTI 头（当前目标函数实际情况）**，patch 从 offset 0 开始：

```
target+0:  LDR X16, #8     (0x58000050)
target+4:  BR  X16         (0xD61F0200)
target+8:  .quad trampoline+0           ← 覆盖原第 3、4 条指令
```

**有 BTI 头**，patch 从 offset +4 开始，保留 BTI：

```
target+0:  BTI c/j/jc      (保留)
target+4:  LDR X16, #8
target+8:  BR  X16
target+12: .quad trampoline+0
```

### 3.2 Trampoline 布局（v3，64 字节）

```
[0]              BTI j           ← BR X16 的合法目标
[4]              B hook_func     ← 直接跳转到 hook 函数（无 BTI 要求）
[8]              BTI c           ← hook 调 orig 时 BLR 的合法目标
[12..12+N-1]     原始指令（N≤20B）
[12+N]           LDR X30, #8    (0x580000DE)
[12+N+4]         RET            (0xD65F03C0)
[12+N+8]         .quad (target + copy_len)
```

hook 函数调用原函数时，传入 `trampoline + 8`（`TRAMPOLINE_CODE_OFFSET = 8`），BLR 落在 BTI c 上。

### 3.3 内存写入约束

- 内核文本页写入：**必须**用 `aarch64_insn_patch_text()`，`set_memory_rw` 对核心文本页无效
- trampoline 分配：用 `module_alloc()`，写完后调 `set_memory_x()` 赋予执行权限
- `write_u64_to_page()`：8 字节拆两个 u32 用 `patch_text` 写入

---

## 四、已解决的关键问题

| 坑 | 根因 | 解法 |
|----|------|------|
| vmalloc 分配的 trampoline crash | vmalloc 内存不可执行 | 改用 `module_alloc` + `set_memory_x` |
| `set_memory_rw` 返回 -EINVAL | 对内核文本页无效 | 改用 `aarch64_insn_patch_text` |
| CFI panic（type-hash mismatch） | 间接函数指针调用被 CFI 拦截 | 所有相关函数加 `__nocfi` 属性 |
| BTI fault（BR X16 → trampoline） | trampoline 入口是 BTI c，BR 需要 BTI j | trampoline+0 改为 BTI j |
| BTI fault（return stub BR X16 → 函数中部） | 函数中部无 BTI j | return stub 改用 `LDR X30; RET` |

---

## 五、当前未解决问题（接手后第一优先级）

### PACIASP 导致运行约 130 秒后 crash（pc=lr=0）

**现象**：insmod 成功，hook 安装成功，dmesg 无报错，但约 130 秒后 crash。

**根因**：
- GKI 5.10 实际函数头是 `PACIASP`（0xD503233F），不是 BTI
- `detect_bti()` 返回 false，patch 从 offset 0 开始，覆盖 PACIASP
- trampoline 的 orig_bytes 包含 PACIASP，在 trampoline 中执行时 SP/LR 上下文错误，生成错误的 PAC 签名
- 后续 AUTIASP 校验失败，或 LDR X30 覆盖了已签名的 LR，`RET` 跳到地址 0x0

**正确解法（待实现）**：

```c
/* 在 detect_bti() 之后，额外探测 PACIASP */
#define INSN_PACIASP  0xD503233FU

static bool detect_paciasp(void *target) {
    return *(u32 *)target == INSN_PACIASP;
}
```

处理逻辑：
1. `patch_offset = 4`，保留 target+0 的 PACIASP 不动
2. trampoline 的 orig 区域：手动在 orig_bytes 前写一条 PACIASP（确保 BLR 调 orig 时 LR 被正确签名），后接 target+4 开始的原始指令（不含原 PACIASP）
3. 返回地址 = `target + 4 + copy_len_without_paciasp`

修改涉及文件：`hook_engine.c`（`hook_install` 函数，BTI 探测分支处）

---

## 六、关键内核配置（已设备验证）

```
CONFIG_CFI_CLANG=y
CONFIG_ARM64_BTI_KERNEL=y        # 实际函数头为 PACIASP，非 BTI
CONFIG_ARM64_PTR_AUTH_KERNEL=y   # PAC 已启用
CONFIG_SHADOW_CALL_STACK=y       # x18 = SCS 指针，trampoline 严禁修改
CONFIG_STRICT_MODULE_RWX=y
CONFIG_LTO_CLANG=y               # hook 目标可能被内联，安装前验证符号非零
```

---

## 七、调试方法

```bash
# crash log（pstore 为空，从此处取）
adb pull /data/vendor/diag/last_kmsg ./last_kmsg.txt

# 实时 dmesg
adb shell su -c "dmesg -w | grep kweave"
```

---

## 八、目录结构

```
F:/strange_env/
├── module/
│   ├── kernel/          # 内核模块源码
│   ├── include/         # 头文件
│   ├── userspace/       # userspace 工具（verify_phase1）
│   ├── tests/           # 测试
│   ├── Makefile
│   └── Dockerfile
├── docs/
│   ├── handover.md      # 本文件
│   ├── architecture_analysis.md
│   ├── constraints_and_risks.md
│   └── integration_test_log.md
└── kernel-headers/      # GKI 5.10 头文件
```
