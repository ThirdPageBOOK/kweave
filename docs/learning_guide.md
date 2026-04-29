# hide_module 项目完全学习指南

**目标读者**：零基础，想理解这个项目的每一行代码背后的原理  
**项目设备**：Xiaomi 23046RP50C, Android 15, kernel 5.10.236 GKI  
**项目目标**：让 Tencent Arena Breakout（终结战场）的 ACE 反作弊系统检测不到设备已 root / BL 解锁

---

## 第一章：为什么需要这个项目？

### 1.1 玩游戏时发生了什么

你在手机上安装了竞技类游戏（Arena Breakout）。游戏启动时，内置的反作弊系统 ACE 会扫描你的手机，检查是否有作弊行为。问题是：**ACE 把"BL 解锁"和"root 权限"本身也视为作弊风险**，检测到就拒绝进入游戏或封号。

但 BL 解锁只是让你有更高的系统权限，并不代表你在作弊。这对想要刷机、调试、开发的用户很不公平。

**本项目的目标**：让 ACE 看到的一切都是"正常手机"，即使你已经 root / BL 解锁。

### 1.2 ACE 具体检测什么

ACE 反作弊会检查多个层面：

| 检测内容 | 检测方式 |
|---------|---------|
| BL 是否解锁 | 读取 `ro.boot.verifiedbootstate` 属性（值为 `orange` = 解锁） |
| 是否 root | 检查是否有 `su` 程序，检查 `/proc/modules` 里的可疑内核模块 |
| 内核模块 | 读取 `/proc/modules` 列出所有已加载模块 |
| 文件系统 | 检查 `/data/local/tmp/su`、`/system/bin/su` 等 root 特征路径 |
| 进程状态 | 读取 `/proc/self/status` 看进程权限，读取 `/proc/self/maps` 看内存映射 |

### 1.3 为什么普通方法不行

**Magisk hide（用户空间方案）**：Magisk 可以在用户空间伪装，但 ACE 有内核级检测，可以绕过用户空间的欺骗。

**修改系统属性**：修改 `/system/build.prop` 需要重刷，且 ACE 可能直接调用底层接口读取真实值。

**只有内核模块才能做到**：
- 内核运行在最高特权级别（EL1），比任何用户程序（EL0）都有更高权限
- 内核模块可以 hook 内核函数，在数据返回给用户程序之前修改它
- 这种修改对 ACE 来说是透明的——它看到的已经是被修改过的数据

---

## 第二章：Android 与 Linux 内核基础

### 2.1 Android 的启动验证链

```
Bootloader（BL）
    ↓ 验证签名
Android Verified Boot（AVB）
    ↓ 验证
内核（kernel）
    ↓
系统分区（/system, /vendor）
    ↓
用户空间（init → zygote → app）
```

**BL 解锁**意味着：Bootloader 不再强制验证后续镜像的签名。你可以刷入自定义 kernel。代价是 `ro.boot.verifiedbootstate` 变为 `orange`（正常为 `green`）。

### 2.2 Linux 内核特权级别（ARM64）

ARM64 处理器有多个特权级别（Exception Level，EL）：

```
EL3  — Secure Monitor（TEE，最高特权）
EL2  — Hypervisor（虚拟化）
EL1  — 内核（Kernel）← 我们的代码运行在这里
EL0  — 用户空间（App, ACE）← ACE 运行在这里
```

EL1（内核）可以：
- 访问所有内存
- 控制内存映射（哪些地址可读/写/执行）
- 拦截所有系统调用
- 修改任何内核数据结构

这就是为什么内核模块可以对 ACE "说谎"。

### 2.3 内核模块是什么

内核模块（`.ko` 文件）是可以动态加载到内核的代码，加载后与内核本身处于同一特权级别，可以：
- 调用任何内核函数
- 访问任何内核数据结构
- 修改内核代码（通过 inline hook）

```bash
insmod hide_module.ko   # 加载模块
rmmod hide_module       # 卸载模块
lsmod                   # 列出已加载模块（我们会让自己从这里消失）
```

---

## 第三章：Hook 技术原理

"Hook"的中文直译是"钩子"。思路是：在函数被调用时，拦截这次调用，先执行我们的代码，再决定是否调用原函数。

### 3.1 函数调用的本质

在 ARM64 中，调用一个函数就是跳转到其地址：

```asm
BL  some_function    ; 直接调用（地址编码在指令里）
BLR X0               ; 间接调用（地址在寄存器 X0 里）
```

函数的第一条指令在内存中有一个固定地址。如果我们**把这个地址处的指令改掉**，就能劫持调用。

### 3.2 Inline Hook 的原理

假设内核中有函数 `do_faccessat`，它原来的代码是：

```
地址 0xFFFFFFF000A1B2C0:
  指令1: PACIASP          ← 第一条指令（签名栈指针）
  指令2: STP X29,X30,[SP,#-X]
  指令3: MOV X29,SP
  指令4: ...
```

我们把前几条指令**覆盖**为一个"跳板"（trampoline jump）：

```
地址 0xFFFFFFF000A1B2C0:
  指令1: LDR X16, #8     ← 新指令：从PC+8读取64位地址到X16
  指令2: BR  X16         ← 新指令：跳转到X16
  8字节: 0xFFFF...       ← 我们hook函数的地址（64位）
```

当任何代码调用 `do_faccessat` 时：
1. CPU 执行 `LDR X16, #8`，把我们函数的地址读入 X16
2. CPU 执行 `BR X16`，跳转到我们的 hook 函数
3. 我们的 hook 函数先检查条件，决定是否伪造结果

### 3.3 Trampoline（跳板）的作用

问题：hook 函数有时需要调用**原始函数**（原始的 `do_faccessat`），但原始函数的前几条指令已经被我们覆盖了。

解决方案：在安装 hook 前，把被覆盖的原始指令**备份到一块新内存**（trampoline），然后在 trampoline 末尾加一个跳回去的指令：

```
Trampoline 内存（我们分配的）：
  [0]:   BTI c            ← 合法跳转入口（后面解释）
  [4]:   PACIASP          ← 原指令1备份
  [8]:   STP X29,X30,...  ← 原指令2备份
  [12]:  MOV X29,SP       ← 原指令3备份
  [16]:  LDR X16, #8      ← 跳回去的跳板
  [20]:  BR  X16
  [24]:  0xFFFFFFF0...    ← target+16（原函数第5条指令地址）
```

当 hook 函数需要调用原始函数时：

```c
// 在 hook 函数内部
orig_faccessat_t orig = (orig_faccessat_t)(trampoline + 0);
return orig(dfd, filename, mode, flags);  // 调用 trampoline，效果等于调用原函数
```

---

## 第四章：ARM64 安全特性与挑战

GKI（Generic Kernel Image）5.10 启用了多个安全特性，每个都对我们的 hook 有影响。

### 4.1 BTI：分支目标标识（Branch Target Identification）

**问题背景**：
现代处理器为了防止 ROP（Return-Oriented Programming）攻击，引入了 BTI。规则是：
- 间接跳转（`BR X16`、`BLR X16`）的**目标地址的第一条指令**必须是 BTI 指令
- 如果目标不是 BTI，CPU 触发异常（程序崩溃/内核 panic）

**BTI 指令**：
```asm
BTI c    ; 允许 BLR（call）跳入
BTI j    ; 允许 BR（jump）跳入
BTI jc   ; 允许 BR 和 BLR 都跳入
```

**对我们的影响**：

1. **patch 跳板中的 `BR X16`**：我们用 `BR X16` 跳转到 hook 函数。如果内核的 Guarded Page（GP）特性对模块代码生效，hook 函数第一条指令必须是 `BTI j/jc`，否则 crash。

2. **trampoline 中的 `BLR`**：当 hook 函数调用 trampoline（`BLR trampoline+0`），trampoline 的第一条指令必须是 `BTI c`。

**解决方案**：在 trampoline 开头放一条 `BTI c`（已实现），这样 hook 函数用 `BLR` 调用 trampoline 是合法的。

**当前问题**：`BR X16` 跳到 hook 函数时，hook 函数是否需要以 `BTI j` 开头？这取决于模块内存是否有 GP 位。当前测试中所有 fs hooks 都崩溃，疑似此原因，正在排查。

### 4.2 PAC：指针认证码（Pointer Authentication Code）

**作用**：防止 ROP 攻击，通过加密签名保护函数返回地址。

```asm
PACIASP    ; 对栈指针签名（放在函数入口）
AUTIASP    ; 验证栈指针签名（放在函数出口）
```

**对我们的影响**：
- 目标函数（如 `do_faccessat`）的**第一条指令**是 `PACIASP`（值 `0xD503233F`）
- 我们覆盖掉这条指令时，实际上破坏了签名，但这是安全的——因为 `PACIASP` 在函数**入口**执行，我们在它执行**之前**就跳走了，所以签名从未发生，也就无所谓破坏
- trampoline 中备份了原始 `PACIASP`，当通过 trampoline 调用原函数时，`PACIASP` 在 trampoline 中正常执行，一切正常

### 4.3 SCS：影子调用栈（Shadow Call Stack）

**作用**：把函数返回地址存储在一个单独的"影子栈"（通过寄存器 X18 指向），防止栈溢出攻击覆盖返回地址。

**对我们的影响**：
- X18 寄存器是 SCS 指针，**绝对不能修改**
- trampoline 代码只使用 X16，不触碰 X18，安全

### 4.4 CFI：控制流完整性（Control Flow Integrity，Clang CFI）

**作用**：防止函数指针被替换为非预期目标。编译器在每次间接调用前插入类型检查。

**对我们的影响**：
- 不能通过替换函数指针表（如 `file_operations->read`）来 hook
- 必须使用 prologue patch（修改函数入口指令），绕过 CFI
- 这正是我们使用 inline hook 而非函数指针替换的原因

### 4.5 LTO：链接时优化（Link-Time Optimization）

**作用**：编译器可以内联、重排函数，使得某些"函数"在最终二进制中不存在。

**对我们的影响**：
- hook 目标函数可能被内联，`kallsyms` 中可能找不到
- 必须先检查符号地址非零，才能安装 hook

### 4.6 STRICT_MODULE_RWX：模块内存权限

**作用**：内核代码页默认不可写（只读+可执行），防止代码被随意修改。

**对我们的影响**：
- 修改目标函数指令前，必须先调用 `set_memory_rw()` 使页面可写
- 修改后调用 `set_memory_ro()` 恢复只读
- 我们用 `aarch64_insn_patch_text()` 完成这个过程（它内部自己管理权限）

---

## 第五章：项目架构

### 5.1 模块目录结构

```
strange_env/
├── core/
│   ├── include/
│   │   ├── hook_engine.h    ← hook 引擎接口定义
│   │   ├── hide_path.h      ← 路径隐藏接口
│   │   ├── sym_resolver.h   ← 符号解析接口
│   │   └── uid_table.h      ← UID 过滤接口
│   └── kernel/
│       ├── main.c           ← 模块入口/出口
│       ├── hook_engine.c    ← ARM64 inline hook 引擎
│       ├── fs_hooks.c       ← 文件系统 hook（隐藏文件/目录）
│       ├── proc_hooks.c     ← /proc 伪装
│       ├── hide_path.c      ← 路径黑名单管理
│       ├── sym_resolver.c   ← kallsyms 符号解析
│       ├── uid_table.c      ← 目标 UID 管理
│       ├── comm.c           ← 用户空间通信接口
│       └── prop_spoof.c     ← 系统属性伪装
└── docs/
    ├── integration_test_log.md    ← 测试日志（本次开发记录）
    └── project_learning_guide.md  ← 本文件
```

### 5.2 数据流：一次 `access()` 调用的旅程

ACE 调用 `access("/data/local/tmp/su", F_OK)` 检查 su 是否存在：

```
ACE（用户空间，EL0）
  ↓ access() 系统调用
内核系统调用层
  ↓ 调用 do_faccessat()
[我们的 hook_faccessat 拦截]
  ↓ uid_table_check()：检查调用者是 ACE 进程吗？
  ↓ 是ACE → hide_path_match("/data/local/tmp/su")：是黑名单路径吗？
  ↓ 是黑名单 → 返回 -ENOENT（文件不存在）
ACE 得到"文件不存在"，认为没有 su
```

### 5.3 各组件职责

#### sym_resolver.c：符号解析

**问题**：内核安全策略不导出 `kallsyms_lookup_name` 符号（无法直接调用它来查找内核函数地址）。

**解决方案**：用 `kprobe`（内核探针）技术，注册一个 probe 到一个已知函数，从 probe 的元数据中获取 `kallsyms_lookup_name` 的地址，然后用它查找其他符号。

```c
// 简化原理
static struct kprobe kp = { .symbol_name = "kallsyms_lookup_name" };
register_kprobe(&kp);
kallsyms_lookup_name_fn = (void*)kp.addr;  // 得到函数地址
unregister_kprobe(&kp);
// 之后可以用 kallsyms_lookup_name_fn("do_faccessat") 查找任何符号
```

#### uid_table.c：目标 UID 过滤

**问题**：我们的 hook 拦截了所有进程的调用，但只应该对 ACE 生效，不能影响系统正常运作。

**解决方案**：维护一个 UID（User ID，每个 Android 应用有唯一 UID）白名单。只有白名单中的 UID 调用才触发 hook 逻辑，其他一律放行。

```c
// 每个 hook 函数入口
if (!uid_table_check())   // 当前进程 UID 不在目标列表中？
    return orig(...);     // 直接调用原函数，不做任何修改
```

UID 通过用户空间的 `ioctl` / netlink 接口动态添加（见 comm.c）。

#### hook_engine.c：ARM64 Inline Hook 引擎

这是最核心的代码，详见第三章和第四章的分析。主要流程：

1. `hook_install(entry)`:
   - 探测目标函数头部是否有 BTI 指令
   - 备份被覆盖的原始指令
   - 用 `module_alloc()` 分配 trampoline 内存（可执行）
   - 构建 trampoline（BTI c + 原始指令 + 跳回跳板）
   - 先写 `.quad` 地址，再用 `aarch64_insn_patch_text` 原子写 LDR+BR

2. `hook_uninstall(entry)`:
   - 还原原始指令
   - 释放 trampoline 内存

#### fs_hooks.c：文件系统 Hook

Hook 4 个内核函数来隐藏文件/目录：

- `__arm64_sys_getdents64`：目录列举，过滤掉黑名单条目（ls 看不到）
- `do_sys_openat2`：文件打开，拦截黑名单路径（open 失败）
- `do_faccessat`：访问检查，否认路径存在（access 失败）
- `vfs_statx`：stat 查询，否认路径存在（stat 失败）

**重要注意事项**：这些函数是内核内部函数，不只是用户进程调用，内核自己也调用。当内核代码调用时，`filename` 参数是内核地址，不是用户空间地址。用 `strndup_user()` 读取内核地址会崩溃。所以 hook 入口必须先检查 `access_ok(filename, 1)`。

#### proc_hooks.c：/proc 伪装

Hook 内核函数伪装 `/proc` 文件系统内容：

- `m_show`（module show）：隐藏自身模块，使 `lsmod` 和 `/proc/modules` 看不到本模块
- `vfs_read`：过滤 `/proc/cmdline`（隐藏解锁相关信息）、`/proc/self/status`（隐藏权限信息）、`/proc/self/maps`（隐藏可疑内存映射）

**vfs_read 的特殊挑战**：`vfs_read` 是非常底层的函数，hook 内部再分配内存时，`vmalloc` 等函数内部会再次调用 `vfs_read`，导致无限递归。解决方案：per-CPU 递归深度计数器，进入 hook 后递增，退出后递减，检测到已在 hook 内则直接放行。

#### comm.c：用户空间通信

内核模块需要与用户空间程序通信（接收 UID 列表、路径黑名单等）。提供两种接口：

- **Netlink socket**：异步消息传递
- **ioctl（字符设备）**：同步命令/控制接口

用户空间的控制程序发送命令，内核模块接收并更新 UID 表、路径黑名单。

#### prop_spoof.c：系统属性伪装

Android 属性（`ro.boot.verifiedbootstate` 等）通过 `getprop` 读取，底层由 `init` 进程管理。

Hook `security_bprm_committed_creds`（进程启动时的回调），在新进程启动时通过 `LD_PRELOAD` 注入一个动态库，该库拦截 `__system_property_get()` 调用，返回伪造的属性值。

---

## 第六章：关键技术深入

### 6.1 LDR X16, #8 指令编码详解

```
LDR X16, #8  →  机器码 0x58000050
```

解码：
- `0x58` 开头：LDR（literal），从 PC 相对偏移读取
- `#8`：偏移 8 字节，从 LDR 指令自身的 PC 地址加 8 处读取
- `X16`：目标寄存器（编号 16，编码为 `0x10 = 0b10000`）

为什么是 X16？ARM64 规范把 X16（IP0）指定为"过程间调用暂存寄存器"，专门用于 veneers（跳板代码），可以放心使用而不破坏函数调用约定。

### 6.2 为什么先写地址再写指令（避免竞态）

```c
// 错误顺序（有竞态）：
write_instructions(LDR, BR);  // 写好后，别的CPU可能立即执行LDR
write_address(replacement);   // 但此时地址还没写好！LDR读到垃圾值 → crash

// 正确顺序：
write_address(replacement);   // 先写地址
write_instructions(LDR, BR);  // 再写指令（原子写，一次完成）
// 当指令生效时，地址已经就位
```

多核系统中，一个 CPU 在修改代码，另一个 CPU 可能同时执行这段代码。必须保证顺序正确。

### 6.3 module_alloc vs vmalloc

| 特性 | vmalloc | module_alloc |
|------|---------|--------------|
| 地址范围 | vmalloc 区域 | 模块地址空间（接近内核代码） |
| 默认可执行 | 否 | 是 |
| set_memory_x 是否可靠 | 在某些设备上不行 | 不需要 |
| 用于 trampoline | 不推荐 | 推荐 |

`module_alloc` 分配的内存在内核模块地址范围内，内核保证它是可执行的，这对 trampoline 至关重要。

### 6.4 aarch64_insn_patch_text 的原子性

```c
// 签名：
int aarch64_insn_patch_text(void *addrs[], u32 insns[], int cnt);
```

这个函数：
1. 调用 `stop_machine()`：暂停所有 CPU
2. 对每个地址：`set_memory_rw` → 写指令 → icache flush → `set_memory_ro`
3. 恢复所有 CPU

整个过程是原子的：在写指令期间，没有其他 CPU 在运行。

**注意**：外部不能提前调用 `set_memory_rw`，否则内部再次调用时引用计数不匹配，触发 `BUG_ON`（我们踩过这个坑）。

---

## 第七章：当前开发状态

### 7.1 已解决的问题

1. **编译错误：include 顺序**
   - `<linux/types.h>` 必须在 `<linux/dirent.h>` 之前

2. **编译错误：未使用的 label**
   - 合并 `err_restore:` 和 `err_free:`，只保留一个

3. **运行崩溃：双重 set_memory_rw**
   - 不要在外部调用 `set_memory_rw`，只用 `aarch64_insn_patch_text`

4. **运行崩溃：vmalloc 内存不可执行**
   - 改用 `module_alloc()` 分配 trampoline

5. **vfs_read 无限递归**
   - per-CPU 深度计数器防递归

### 7.2 当前测试状态（2026-04-20）

| 组件 | 状态 |
|------|------|
| sym_resolver | ✅ 正常 |
| uid_table | ✅ 正常 |
| hook_engine | ✅ 正常 |
| proc_hooks (m_show) | ✅ 正常 |
| comm (netlink/ioctl) | ✅ 正常 |
| prop_spoof (stub) | ✅ 正常（stub 未完整实现） |
| fs_hooks | ⚠️ 正在排查崩溃 |
| proc_hooks (vfs_read) | ⚠️ 临时禁用 |
| module_hide | ⚠️ 临时禁用（待 fs_hooks 稳定后启用） |

### 7.3 fs_hooks BTI 崩溃：根因与修复

**根因确认**：`BR X16`（patch 跳板）跳到 hook 函数时，hook 函数以 `PACIASP`（非 BTI j）开头，触发 BTI hardware fault。

**修复方案（trampoline v3 BTI-safe）**：

```
旧设计：patch .quad → hook_func      ← BR X16 要求 hook_func 以 BTI j 开头
新设计：patch .quad → trampoline+0   ← trampoline+0 是 BTI j，合法！
         trampoline+0: BTI j
         trampoline+4: B hook_func    ← 直接分支，无 BTI 要求
         trampoline+8: BTI c          ← hook调orig用BLR，此处合法
```

`TRAMPOLINE_CODE_OFFSET` 改为 8（hook 函数调 orig 时 BLR 到 `trampoline+8 = BTI c`）。

**状态**：trampoline v3 已实现，所有 4 个 fs hook 重新启用，待设备测试。

---

## 第八章：如何参与/继续开发

### 8.1 编译环境

```bash
# 需要：Android NDK / GKI 内核源码 / 目标设备的 kernel headers
# 基于 GKI 5.10 编译：
make -C /path/to/kernel M=$(pwd) modules
```

### 8.2 设备调试

```bash
adb push hide_module.ko /data/local/tmp/
adb shell su -c insmod /data/local/tmp/hide_module.ko
adb shell su -c dmesg | grep hide_module  # 查看日志
adb shell su -c rmmod hide_module
```

### 8.3 调试 tip

- 崩溃后查 `adb shell su -c dmesg` 中的 panic 信息
- 用 `pr_info` / `pr_warn` / `pr_err` 在关键路径打日志
- 二分法：逐个启用组件，找到崩溃的那个
- BTI fault 通常表现为 `Unhandled SIGILL` 或 `bad mode in EL1h`

---

## 附录：名词速查

| 术语 | 全称/中文 | 简释 |
|------|----------|------|
| BL | Bootloader | 手机启动加载程序 |
| GKI | Generic Kernel Image | Android 通用内核镜像 |
| BTI | Branch Target Identification | 分支目标标识（防 ROP） |
| PAC | Pointer Authentication Code | 指针认证码（防篡改） |
| SCS | Shadow Call Stack | 影子调用栈（防栈溢出） |
| CFI | Control Flow Integrity | 控制流完整性（防函数指针劫持） |
| LTO | Link-Time Optimization | 链接时优化 |
| ACE | Anti-Cheat Expert | 腾讯 ACE 反作弊系统 |
| EL | Exception Level | ARM64 特权级别（EL0-EL3） |
| hook | - | 拦截函数调用 |
| trampoline | 跳板 | 备份原始指令+跳回的内存块 |
| prologue patch | 函数头部修补 | 覆盖函数入口指令实现 hook |
| kallsyms | kernel all symbols | 内核符号表 |
| kprobe | kernel probe | 内核探针，动态调试工具 |
| UID | User ID | Android 应用用户 ID |
| RCU | Read-Copy-Update | 无锁并发读写机制 |
