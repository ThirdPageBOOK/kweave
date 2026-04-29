# 开发约束与风险清单

> 每次编码前必须过一遍此文件  
> 设备：Xiaomi 23046RP50C | 内核：5.10.236 GKI | Android 15 | Qualcomm Snapdragon 8 Gen1 (taro)

---

## 一、准确性约束

### 1.1 内核符号可信度

`kptr_restrict = 2`：`/proc/kallsyms` 对非 root 进程返回全零地址，root 进程可读但地址仍为零（GKI 强制策略）。

**已确认存在的符号**（地址待运行时解析，不可硬编码）：

| 符号 | 类型 | 备注 |
|------|------|------|
| `prepare_creds` | T | 已确认 |
| `commit_creds` | T | 已确认 |
| `kallsyms_lookup_name` | T | 已确认，可用于运行时符号解析 |
| `vfs_read` | T | 已确认 |
| `vfs_statx` | t | 已确认（小写 t = 非导出，hook 需通过 kallsyms 获取地址） |
| `do_sys_openat2` | t | 已确认（小写 t） |
| `do_faccessat` | t | 已确认（小写 t） |
| `__arm64_sys_getdents64` | T | 已确认 |
| `security_file_open` | T | 已确认 |
| `m_show` | t | 已确认，/proc/modules 遍历函数 |
| `modules_open` | t | 已确认 |
| `aarch64_insn_patch_text` | T | 已确认，可用于内核代码 patch |
| `aarch64_insn_patch_text_nosync` | T | 已确认 |
| `register_kprobe` | T | 已确认，kprobe 可用 |

**✅ 新增已确认符号**（本轮验证）：

| 符号 | 类型 | 备注 |
|------|------|------|
| `set_memory_rw` | T | 已确认，导出符号 |
| `set_memory_ro` | T | 已确认，导出符号 |
| `set_memory_nx` | T | 已确认 |
| `set_memory_x`  | T | 已确认 |
| `kobject_del`   | T | 已确认，用于 sysfs 自隐藏 |
| `module_mutex`  | D | 已确认为数据符号，自隐藏需持此锁 |

**⚠️ 需验证的符号**（编码时不得直接使用，必须先在设备上确认）：

- `ksys_getdents64` — 未确认是否存在（已找到 `__arm64_sys_getdents64`，两者是否同一路径需验证）
- `proc_modules_operations` — 未确认具体符号名
- `__system_property_get` — 用户空间 hook，需确认 bionic 版本对应函数签名
- `flush_icache_range` — 需验证在 ARM64 GKI 上的确切名称

---

### 1.2 禁止编造规则

- 严禁假设任何未在上表确认的内核函数存在
- 严禁硬编码任何内核符号地址
- 对标注"需验证"的函数，代码中必须写 `/* 需验证：函数名 */` 注释
- 所有内核结构体偏移必须通过运行时计算，不得基于特定内核版本硬编码

---

## 二、内核安全特性约束

从 `/proc/config.gz` 读取的实际配置：

| 配置项 | 状态 | 对开发的影响 |
|--------|------|------------|
| `CONFIG_CFI_CLANG=y` | **启用** | ⚠️ 间接函数调用必须通过 CFI 跳转表（`.cfi_jt` 后缀），直接 hook 函数指针会触发 CFI 崩溃 |
| `CONFIG_LTO_CLANG=y` | **启用** | ⚠️ LTO 可能内联函数，导致预期的 hook 目标在二进制中不存在 |
| `CONFIG_SHADOW_CALL_STACK=y` | **启用** | ⚠️ 影响栈布局，trampoline 实现必须保护 x18 寄存器（SCS 指针） |
| `CONFIG_STRICT_MODULE_RWX=y` | **启用** | ⚠️ 模块内存页严格 RWX 分离，不可直接写可执行页，需先修改页属性 |
| `CONFIG_RANDOMIZE_BASE=y` | **启用** | KASLR 启用，所有地址必须运行时通过 `kallsyms_lookup_name` 解析 |
| `CONFIG_ARM64_BTI_KERNEL=y` | **启用** | ⚠️ 每个合法跳转目标头部必须有 BTI 指令，prologue patch 必须保留 BTI 或 patch 跳过它 |
| `CONFIG_ARM64_PTR_AUTH=y` | **启用** | ⚠️ 指针认证启用，RET 指令受保护；trampoline 返回必须使用 RETAA/RETAB 或正确的 PAC 处理 |
| `CONFIG_KPROBES=y` | **启用** | ✅ kprobe 可用，作为备选 hook 方案 |
| `CONFIG_FTRACE=y` | **启用** | ✅ ftrace 可用，作为备选 hook 方案 |
| `CONFIG_KALLSYMS=y` | **启用** | ✅ 符号表可查，运行时解析可行 |
| `CONFIG_MODULES=y` | **启用** | ✅ 支持加载内核模块 |

### CFI 专项说明（高危）

`CONFIG_CFI_CLANG` 是本项目最大的技术障碍之一。

- CFI 对每个间接调用点做类型校验，调用目标必须是合法的同类型函数
- Hook 函数指针（如 `file_operations->read`）时，替换目标必须与原函数类型签名完全匹配
- 直接 patch 函数 prologue（inline hook）不受 CFI 限制，但需绕过 `STRICT_MODULE_RWX`
- **推荐 hook 路径**：优先使用 prologue patch（inline hook）而非函数指针替换，规避 CFI

### BTI 专项说明（已验证）

`CONFIG_ARM64_BTI_KERNEL=y` — **实际验证结论（2026-04-20）**：

> V7 验证模块在真实设备上扫描了所有 hook 目标函数的第一条指令，结果全部为 **`0xD503233F` = `PACIASP`**，不是 BTI。

- `detect_bti()` 对所有目标返回 false → `patch_offset=0`，从第一条指令开始 patch
- BTI 检测代码保留（防御性设计），但不影响当前设备的实际行为

### PTR_AUTH 专项说明（已验证，与之前文档相反）

**实际验证结论（2026-04-20）**：

> 所有 hook 目标函数第一条指令为 `PACIASP`（0xD503233F），说明 **`CONFIG_ARM64_PTR_AUTH_KERNEL` 实际上是启用的**（之前文档记录"未启用"是错误的）。

**影响与处理方式**：

1. `PACIASP` 被 patch 覆盖（替换为 LDR X16,#8 + BR X16）— **安全**，因为跳转在函数入口，PAC 尚未签名
2. Trampoline 保存了原始 `PACIASP` 字节，trampoline 执行时运行 `PACIASP`，以当前 SP 和 LR 签名返回地址，函数末尾 `AUTIASP + RET` 验证通过 — **安全**
3. **无需修改 hook_engine.c 代码**，当前实现已正确处理此情况

### SHADOW_CALL_STACK 专项说明

- `x18` 寄存器被 SCS 占用，存储影子栈指针
- trampoline 代码中**严禁修改或使用 x18**
- 保存/恢复寄存器时需显式跳过 x18

---

## 三、隐蔽性约束

### 3.1 ACE 已知检测手段（需逐一规避）

| ACE 检测手段 | 规避要求 |
|------------|---------|
| 内核模块链表遍历 | 必须从 `modules` 链表中摘除自身，同时处理 `/proc/modules` 和 `/sys/module/` |
| 函数 prologue 扫描 | hook 修改的字节数必须最小化；trampoline 需放在不易被扫描的内存区域 |
| `/proc/self/maps` 扫描 | hook 相关内存映射必须对目标 UID 过滤 |
| 设备节点扫描 | 禁止使用任何已知 root 工具的设备节点名；优先使用匿名 inode |
| 内核字符串扫描 | 所有字符串常量不得包含 `ksu`、`apatch`、`magisk`、`root` 等关键词 |
| SELinux 上下文校验 | 维持 SELinux enforcing；对目标进程设置正确 context |
| 属性组合对比 | 属性伪造必须多属性联动，不可只改单个属性 |
| 驱动设备节点扫描 | 使用匿名 inode，不创建具名 `/dev/` 节点 |
| 时序攻击 | hook 路径代码必须尽量精简，减少额外延迟 |

### 3.2 指纹清除要求

以下所有标识符在 fork 后必须全部替换，不允许保留任何原始值：

| 类别 | 必须替换的值 |
|------|------------|
| 内核符号前缀 | `ksu_*`、`apatch_*`、`sukisu_*` |
| 设备节点 | `/dev/ksu`、`/dev/apatch` |
| IOCTL 魔数 | `'K'`（0x4B） |
| 匿名 inode 名 | `[ksu_driver]` |
| reboot 魔数 | `0xDEADBEEF`、`0xCAFEBABE` |
| Supercall 魔数 | `0x1158` |
| 数据路径 | `/data/adb/ksu/`、`/data/adb/apatch/` |
| APK 包名 | `me.weishu.kernelsu`、`me.bmax.apatch`、`com.sukisu.ultra` |
| 守护进程名 | `apd`、`ksud` |

### 3.3 新标识符生成规则

- 所有新魔数必须选择**看起来像合法内核值**的数字，避免明显的调试魔数
- 内核符号前缀选择无语义的短前缀
- 数据路径选择系统目录下不起眼的子目录名
- 匿名 inode 名使用常见内核 inode 名格式

---

## 四、稳定性约束

| 规则 | 说明 |
|------|------|
| per-UID 隔离 | hook 只对注册的目标 UID 生效，其他进程完全直通，避免系统范围异常 |
| 原子操作 | hook 安装/卸载必须原子完成，避免 CPU 竞争导致执行到半改状态的指令 |
| 不修改核心调度路径 | 不 hook `schedule()`、`do_fork()` 等高频核心路径，风险远大于收益 |
| 内存分配 | 在 hook 回调中禁止使用可能睡眠的内存分配（`GFP_KERNEL`），必须用 `GFP_ATOMIC` |
| 不破坏 RCU | 遍历/修改内核链表时必须正确使用 RCU 读锁 |
| 异常处理 | 每个 hook 函数必须有 fallback，符号解析失败时静默跳过而非 panic |

---

## 五、已知未解决问题

| 问题 | 严重程度 | 当前状态 |
|------|---------|---------|
| **BTI 指令头 patch 策略** | 🔴 高 | CONFIG_ARM64_BTI_KERNEL=y，patch 前必须检测 BTI 头，动态选择 patch 偏移 |
| **PTR_AUTH trampoline 返回** | 🔴 高 | CONFIG_ARM64_PTR_AUTH=y，trampoline 返回路径需正确处理 PAC，需验证 |
| **V4: module_hide 需持 module_mutex** | 🟡 中 | module_mutex 已确认存在（D 类型符号），需通过 kallsyms 获取并持锁后执行 list_del |
| **CFI 对函数指针 hook 的限制** | 🔴 高 | 需要通过 prologue patch 绕过，具体方案待验证 |
| **STRICT_MODULE_RWX 下的代码 patch** | 🔴 高 | 需要先调用 `set_memory_rw` 解除保护再 patch，`set_memory_rw` 符号需验证 |
| **LTO 导致目标函数被内联消失** | 🔴 高 | 部分小函数可能被 LTO 内联，hook 目标不存在。需在设备上逐一验证符号 |
| **kptr_restrict=2 下地址全零** | 🟡 中 | `kallsyms_lookup_name` 在内核模块内部调用可绕过，需验证 GKI 是否导出此函数 ✅ 已确认存在 |
| **ACE 反 hook 扫描的具体深度** | 🟡 中 | ACE 的 prologue 扫描范围（几字节）未知，需通过逆向 ACE so 确认 |
| **属性系统完全在用户空间** | 🟡 中 | /dev/__properties__/ 通过 mmap 实现，内核层无拦截点。必须在目标进程内注入，通过 zygote hook 或 linker hook 拦截 __system_property_read_callback |
| **Android 15 linker namespace 隔离** | 🟡 中 | 用户空间属性 hook 可能因 linker namespace 失效，需验证注入路径 |
| **Tricky Store 与本项目的集成接口** | 🟡 中 | 需确认 Tricky Store 当前版本的 KPM 加载接口 |
| **Play Integrity 密钥吊销时效** | 🟡 中 | Tricky Store 依赖的 attestation key 可能被 Google 吊销，非本项目可控范围 |
| **`do_sys_openat2` / `do_faccessat` 为非导出符号** | 🟡 中 | 小写 t 符号，需通过 `kallsyms_lookup_name` 获取地址，不可直接链接引用 |
| **`m_show` 存在多个版本** | 🟡 中 | 发现 `m_show` 和 `m_show.15654` 两个符号，需确认 `/proc/modules` 实际使用哪个 |

---

## 六、编码检查清单

每次提交代码前逐项确认：

- [ ] 所有使用的内核符号已在"已确认存在"列表中，或标注了"需验证"
- [ ] 没有硬编码任何内核地址
- [ ] hook 回调中没有使用 `GFP_KERNEL` 分配
- [ ] trampoline 代码没有修改 `x18` 寄存器
- [ ] 函数指针替换类 hook 已确认 CFI 兼容性
- [ ] 新增字符串常量不包含已知 root 工具关键词
- [ ] 新增设备节点 / 路径 / 魔数已替换为自定义值
- [ ] per-UID 检查在 hook 最开始执行，非目标 UID 立即返回原始函数
- [ ] 符号解析失败时有静默 fallback，不会导致 panic
- [ ] RCU 锁使用正确（链表操作）
