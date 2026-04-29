# 新 Root 管理器：反检测架构设计

> 目标：内核级 root 管理器，对目标进程完全隐藏异常设备状态  
> 约束：闭源内核，不可修改内核源码  
> 技术基础：APatch/KernelPatch 内联 hook 方案 + SukiSU-Ultra KPM 模块系统

---

## 设备环境

| 项目 | 信息 |
|------|------|
| **设备型号** | Xiaomi 23046RP50C |
| **制造商** | Xiaomi |
| **Android 版本** | 15 |
| **内核版本** | 5.10.236-android12-9（GKI） |
| **SoC** | Qualcomm Snapdragon（taro 平台，骁龙8 Gen1） |
| **CPU 架构** | ARM64 (arm64-v8a) |
| **BL 状态** | `orange`（已解锁） |
| **flash.locked** | `0`（已解锁） |
| **目标游戏** | 暗区突围（腾讯） |
| **反作弊 SDK** | ACE（腾讯 Anti-Cheat Expert） |

---

## 架构约束与技术方向

内核闭源，**KernelSU 方案完全排除**。

可行技术路线：
- **APatch/KernelPatch**：对运行中的内核二进制进行内联 hook，无需源码
- **SukiSU-Ultra KPM**：动态结构体内省，自动适配不同内核版本偏移
- 内核为 **GKI（Generic Kernel Image）**，部分符号可通过 `/proc/kallsyms` 解析

---

## 检测层分析

### Layer 1 — Build Props / Boot 状态

| 属性 | 当前值 | 暴露内容 |
|------|--------|---------|
| `ro.boot.verifiedbootstate` | `orange` | BL 已解锁 |
| `ro.boot.flash.locked` | `0` | BL 已解锁 |
| `ro.debuggable` | 待查 | 调试版本 |
| `ro.secure` | 待查 | 不安全构建 |
| `ro.boot.selinux` | 待查 | SELinux 状态 |

**缓解方案**：Hook `__system_property_get`，对目标 UID 返回伪造的干净值。

---

### Layer 2 — 内核层面特征

| 检测向量 | 暴露内容 |
|---------|---------|
| `/proc/modules` | 已加载 LKM 模块可见 |
| `/proc/kallsyms` | 内核符号地址泄漏 |
| `/proc/cmdline` | 启动参数暴露 BL 状态 |
| `/sys/fs/selinux/enforce` | SELinux permissive |
| `kptr_restrict` | 内核指针暴露 |

**缓解方案**：Hook `vfs_read` / `seq_show`，对目标进程 UID 过滤输出内容。

---

### Layer 3 — 文件系统特征

游戏/ACE 扫描的已知路径：

```
/su  /sbin/su  /system/xbin/su  /system/bin/su
/data/adb/
/data/adb/magisk/
/data/adb/apatch/
/data/adb/ksu/
/sbin/.magisk/
/dev/ksu
/dev/apatch
```

同时扫描 Root 管理器 APK 包名（通过 `PackageManager`）。

**缓解方案**：Hook `getdents64`、`openat`、`faccessat`、`newfstatat`，对目标 UID 的封禁路径返回 `ENOENT`。

---

### Layer 4 — Play Integrity API

| 等级 | 绕过难度 | 方法 |
|------|---------|------|
| MEETS_BASIC_INTEGRITY | 易 | 属性伪造 |
| MEETS_DEVICE_INTEGRITY | 中 | 属性伪造 + 模块隐藏 |
| MEETS_STRONG_INTEGRITY | 极难 | 需 TEE 级别干预 |

**策略**：先覆盖 BASIC 和 DEVICE 等级（属性伪造 + 完整隐藏），暗区突围目前不依赖 STRONG 级别。

---

### Layer 5 — ACE（腾讯 Anti-Cheat Expert）专项

ACE 是腾讯自研反作弊 SDK，在暗区突围中以内核驱动模式运行，检测手段比通用方案更激进：

| ACE 检测手段 | 说明 |
|------------|------|
| **内核驱动扫描** | 遍历内核模块链表，检测未签名 / 可疑模块 |
| **内存完整性校验** | 对系统关键函数做 prologue 校验，检测 inline hook |
| **进程树分析** | 检测异常父子进程关系 |
| **`/proc/self/maps` 扫描** | 检测注入的 so 库和 hook trampoline 内存区域 |
| **系统调用时序分析** | hook 引入的额外延迟可被统计检测 |
| **SELinux 上下文校验** | 检测 `u:r:su:s0` 等异常 SELinux label |
| **属性完整性** | 对比多个属性组合，检测单点伪造 |
| **驱动设备节点扫描** | 扫描 `/dev/` 下的异常设备节点 |

**ACE 专项缓解策略**：
1. Hook 必须使用 **跳板（trampoline）** 方式，最小化 prologue 修改字节数，躲避 prologue 完整性校验
2. 隐藏内核模块：在 `modules` 链表遍历路径上 hook，从链表中动态摘除自身
3. 过滤 `/proc/self/maps` 输出，移除 hook 相关内存映射
4. 维持 SELinux enforcing 状态，仅对 root 进程设置正确的 SELinux 上下文
5. 属性伪造需要**多属性联动**，不能只改一个

---

### Layer 6 — 运行时自检

| 技术 | 检测目标 |
|------|---------|
| `ptrace` 自附着 | 调试器检测 |
| `/proc/self/status` 中 `TracerPid` | 非零即被调试 |
| 时序攻击 | hook 开销统计 |
| 函数 prologue 扫描 | 内联 hook 特征字节 |

**缓解方案**：过滤 `/proc/self/status` 的 `TracerPid` 字段；使用低开销 trampoline 降低时序特征。

---

## 整体架构图

```
┌──────────────────────────────────────────────────┐
│           暗区突围进程（目标 UID）                  │
│                                                  │
│  所见：干净的 /proc 输出                           │
│         正常的 build props                        │
│         不存在 su / root 路径                     │
│         不存在内核模块                             │
│         verified boot = green                    │
│         SELinux = enforcing                      │
└────────────────────┬─────────────────────────────┘
                     │ syscalls
┌────────────────────▼─────────────────────────────┐
│           内核内联 Hook 层（KPM 模块）              │
│                                                  │
│  Hook 目标系统调用：                               │
│    getdents64   → 隐藏 root 相关目录/文件           │
│    openat       → 封禁 root 路径访问               │
│    faccessat    → 否认 root 路径存在               │
│    newfstatat   → 否认 root 路径 stat             │
│    vfs_read     → 过滤 /proc 输出                 │
│    seq_show     → 过滤 /proc/modules              │
│                                                  │
│  per-UID 过滤表：                                 │
│    [暗区突围 UID]  → 全隐藏模式                    │
│    [其他 UID]     → 直通，不干预                   │
└────────────────────┬─────────────────────────────┘
                     │
┌────────────────────▼─────────────────────────────┐
│              真实内核状态                          │
│  （模块已加载，su 存在，adb 活跃）                  │
└──────────────────────────────────────────────────┘
```

---

## 实施阶段

### Phase 1 — 内联 Hook 引擎（基础）

目标：在闭源 GKI 5.10 内核上建立可靠的 hook 机制。

- ARM64 内联 hook trampoline 实现
- 通过 `/proc/kallsyms` 解析目标函数地址（需绕过 `kptr_restrict`）
- 使用 `SukiSU-Ultra/kernel/kpm/super_access.c` 动态结构体内省适配内核版本差异

**关键参考**：`SukiSU-Ultra/kernel/kpm/super_access.c`

---

### Phase 2 — per-UID 过滤表

目标：构建每进程隐藏决策引擎，只对目标 UID 撒谎。

- 通过 manager app 注册目标 UID（supercall 接口）
- 内核哈希表存储：`uid → hide_flags`
- 每个 hook 入口检查：`current_uid() → 查表 → 应用过滤`

**关键参考**：`KernelSU/kernel/manager/manager_identity.h`

---

### Phase 3 — 文件系统 Hook 层

Hook VFS 层，对目标进程隐藏所有 root 特征文件。

```c
// 优先 hook 目标
getdents64   // 目录列举 — 隐藏文件/目录
openat       // 文件打开 — 封禁已知路径
faccessat    // 访问检查 — 否认路径存在
newfstatat   // stat 查询 — 否认路径存在
readlinkat   // 符号链接解析 — 阻断 /proc/self/exe 泄漏
```

**关键参考**：`KernelSU/kernel/hook/syscall_hook_manager.c`

---

### Phase 4 — /proc 过滤

对目标 UID 过滤敏感 `/proc` 条目：

| 文件 | 过滤内容 |
|------|---------|
| `/proc/modules` | 移除自身模块条目 |
| `/proc/kallsyms` | 隐藏 hook 相关符号 |
| `/proc/cmdline` | 清理 BL 解锁相关启动参数 |
| `/proc/self/maps` | 移除注入内存区域 |
| `/proc/self/status` | 将 `TracerPid` 清零 |
| `/sys/fs/selinux/enforce` | 返回 `1`（enforcing） |

**Hook 方法**：拦截相关 `proc_ops` / `file_operations` 的 `seq_show`

---

### Phase 5 — 属性伪造

拦截目标进程的属性读取：

- Hook bionic libc 的 `__system_property_get`（通过 KPM 注入用户空间）
- 对目标 UID 返回联动伪造值表（多属性同时伪造，避免被对比检测）

伪造目标值：

| 属性 | 伪造值 |
|------|--------|
| `ro.boot.verifiedbootstate` | `green` |
| `ro.boot.flash.locked` | `1` |
| `ro.debuggable` | `0` |
| `ro.secure` | `1` |

---

### Phase 6 — ACE 内核模块自隐藏

ACE 会遍历内核模块链表，需在链表遍历路径 hook 以动态摘除自身：

- Hook `modules_op` / `seq_show` 中的模块遍历函数
- 在 `/proc/modules` 和 `/sys/module/` 两个路径同时处理
- 避免使用 `/dev/` 下可被扫描的设备节点，改用匿名 inode（KernelSU 方案）

---

### Phase 7 — Manager App 接口

用户空间控制面：

- 注册/注销目标 UID（游戏包名 UID）
- 更新隐藏路径黑名单
- 查询当前 hook 状态
- 接口设计参考 APatch supercall：`syscall(45, key, CMD, args)`

---

## 关键源文件速查

| 优先级 | 项目 | 文件 | 用途 |
|--------|------|------|------|
| 1 | APatch | `app/src/main/cpp/uapi/scdefs.h` | Supercall 接口设计参考 |
| 2 | APatch | `apd/src/supercall.rs` | 添加目标 UID 注册命令 |
| 3 | SukiSU-Ultra | `kernel/kpm/super_access.c` | 闭源内核结构体兼容 |
| 4 | SukiSU-Ultra | `kernel/kpm/kpm.h` | KPM 模块生命周期 |
| 5 | KernelSU | `kernel/hook/syscall_hook_manager.c` | Syscall hook 编排 |
| 6 | KernelSU | `kernel/policy/app_profile.c` | per-UID profile 模式 |
| 7 | SukiSU-Ultra | `kernel/app_profile.c` | 更简洁的权限提升参考 |

---

## 当前最大挑战

| 挑战 | 说明 | 优先级 |
|------|------|--------|
| **ACE Prologue 校验** | ACE 主动扫描 hook 特征字节，trampoline 设计必须极度隐蔽 | 🔴 极高 |
| **ACE 内核模块扫描** | 直接遍历内核链表，需在链表层面自我隐藏 | 🔴 极高 |
| **属性联动伪造** | 多属性需同时一致，单点伪造会被对比发现 | 🟡 高 |
| **Play Integrity STRONG** | TEE 级别，内核层无法完全绕过 | 🟡 高（暗区突围可能不检查此级别） |
| **GKI 符号解析** | kptr_restrict 限制 kallsyms 读取，需先提权再解析 | 🟡 高 |
