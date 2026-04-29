# kweave 剩余工作拆解

**更新时间**: 2026-04-23  
**适用范围**: 当前仓库代码、现有交接文档、已记录测试结论  
**目标**: 把项目从“可编译、部分功能原型已存在”推进到“关键路径稳定、可验证、可继续迭代”

---

## 1. 当前判断

从当前代码和文档综合判断，项目已经完成了以下基础：

- 工程骨架已成型：目录结构、构建链路、头文件环境、模块划分都比较清楚
- hook 基础设施已存在：符号解析、hook entry 结构、trampoline 分配与 patch 流程都已实现
- 部分功能已有初版：文件隐藏、`/proc/modules` 过滤、UID 白名单、匿名 inode 通信接口
- 关键风险已被识别：BTI、PAC、CFI、SCS、RWX、LTO、递归、签名不匹配等问题都已经进入文档

但项目还没有到“可交付”状态，主要原因不是代码缺失太多，而是以下三类问题尚未收敛：

- 核心稳定性问题未闭环，尤其是 `hook_engine.c` 的 PAC/BTI/PACIASP 处理结论仍有冲突
- 多个功能模块仍停留在“原型 + 需验证”状态，不是“已证实在目标设备稳定运行”
- 缺少一份统一的收尾路线图，当前信息分散在源码注释、handover 文档和测试日志里

这份文档的任务，就是把这些剩余块拆清楚。

---

## 2. 完成度分层

建议把项目完成度拆成三层来理解，而不是看一个总百分比：

### 2.1 工程骨架

完成度判断：**高**

已具备：

- 模块化源码组织
- 独立构建流程
- 设备与内核版本上下文
- 基础文档
- 基础测试记录

缺口：

- 缺统一的版本状态面板
- 缺一份和当前代码一致的实时状态文档
- 若后续多人协作，缺任务边界和优先级定义

### 2.2 核心功能原型

完成度判断：**中等**

已具备：

- 文件系统 hook 原型
- `/proc/modules` 过滤原型
- UID 白名单
- manager 通信通道骨架
- 属性伪造方向的入口 hook

缺口：

- 多个 hook 点的真实签名仍待设备确认
- `/proc` 过滤目前只稳定到一部分
- userspace 管理工具未真正形成最小闭环
- 属性伪造仍是方案骨架，不是可用实现

### 2.3 稳定性与可交付性

完成度判断：**偏低**

主要缺口：

- 核心 trampoline 执行流还没有完全用真实设备验证收敛
- 至少一个高优先级 crash 风险未形成最终结论
- 部分模块通过“临时禁用”回避问题，不等于问题已解决
- 缺系统化回归测试矩阵

---

## 3. 剩余工作总览

后续工作建议分为 8 个主块：

1. `hook_engine` 稳定性收敛
2. `fs_hooks` 真机逐点验证
3. `proc_hooks` 完整恢复与稳定
4. 模块自隐藏闭环
5. manager/userspace 最小可用闭环
6. `prop_spoof` 路线定型
7. 测试与调试体系补齐
8. 文档、状态同步与收尾整理

其中真正的关键路径是前 4 块。  
`prop_spoof` 和更高级的隐蔽能力可以视目标延后，但前 4 块不稳，整个项目就还只是实验态。

---

## 4. 主块拆解

## 4.1 Block A: `hook_engine` 稳定性收敛

相关文件：

- [module/kernel/hook_engine.c](F:\strange_env\module\kernel\hook_engine.c)
- [module/include/hook_engine.h](F:\strange_env\module\include\hook_engine.h)
- [docs/project_overview.md](F:\strange_env\docs\project_overview.md)
- [docs/logs/test_log.md](F:\strange_env\docs\logs\test_log.md)

### 目标

把当前 hook 引擎从“已有多轮修复、但结论冲突”推进到“对目标设备的函数入口语义有明确、单一、已验证的结论”。

### 当前已知问题

- 文档与源码对 `PACIASP` 的判断冲突
- `TRAMPOLINE_CODE_OFFSET` 的记录在不同文档里不一致
- 当前实现里既保留了 BTI 检测，又假设当前设备函数头是 `PACIASP`
- 需要最终确认 trampoline 中复制原始指令、返回地址计算、orig 调用入口三者是否严格一致

### 必做任务

- 重新梳理 patch 前后的真实执行流
- 明确“无 BTI / 有 BTI / PACIASP 在首条指令”的三种处理分支
- 统一 `copy_len`、`patch_offset`、`orig_len`、`ret_addr` 的定义
- 明确 `TRAMPOLINE_CODE_OFFSET` 的唯一正确值
- 在代码注释、文档、测试记录中同步同一结论

### 重点验证项

- 目标函数首条指令到底是 `PACIASP`、BTI，还是两者之一的设备特例
- 覆盖 `PACIASP` 是否真的安全
- trampoline 中执行原始 `PACIASP` 时，`LR/SP` 上下文是否与原函数语义一致
- `LDR X30; RET` 的返回 stub 是否会和 PAC/AUTIASP 末尾验证冲突
- 复制的指令窗口是否可能截断 PC-relative 指令或对地址敏感指令

### 完成标准

- 至少一个代表性 hook 点可在真实设备稳定运行
- 至少一次长时间运行验证通过，不再出现“数秒后”或“约 130 秒后”崩溃
- `hook_engine.c` 顶部注释与项目文档不再冲突

### 风险等级

**最高**

这是整个项目的第一关键路径。若这一块没有稳定闭环，其他功能都不可靠。

---

## 4.2 Block B: `fs_hooks` 真机逐点验证

相关文件：

- [module/kernel/fs_hooks.c](F:\strange_env\module\kernel\fs_hooks.c)
- [module/kernel/hide_path.c](F:\strange_env\module\kernel\hide_path.c)

### 目标

把 4 个主要文件系统 hook 从“代码已实现”推进到“每个目标点都确认存在、签名正确、运行稳定、行为符合预期”。

### 当前状态

已有 4 个目标：

- `__arm64_sys_getdents64`
- `do_sys_openat2`
- `do_faccessat`
- `vfs_statx`

但当前代码里仍有多个“需验证签名”的注释，说明逻辑虽然写了，ABI 级正确性还没完全实锤。

### 必做任务

- 逐个确认目标符号是否稳定存在
- 逐个确认参数签名是否和当前 GKI 设备一致
- 逐个单独启用测试，再做组合测试
- 确认用户态传入地址与内核态地址判断是否足够稳妥
- 检查 hook 回调中内存分配、用户态拷贝、异常路径是否满足热路径约束

### 逐点验收建议

#### `getdents64`

重点：

- `pt_regs` 参数布局确认
- 目录项删除逻辑在边界条件下不破坏缓冲区
- 连续隐藏多个条目时返回长度正确

#### `openat2`

重点：

- 函数签名确认
- `access_ok(filename, 1)` 是否足够
- `hide_path_match()` 对用户态坏指针、超长路径是否稳妥

#### `faccessat`

重点：

- 参数顺序确认
- 对不存在路径与被伪装成不存在路径的行为差异是否符合预期

#### `statx`

重点：

- `vfs_statx` 不同内核版本的参数顺序差异
- 返回 `-ENOENT` 是否会引出额外检测特征

### 完成标准

- 4 个 hook 点均完成单点验证
- 任意组合启用不触发 crash
- 对非目标 UID 全部直通
- 对目标 UID 行为符合预期

### 风险等级

**高**

它直接决定“隐藏文件系统痕迹”这条主功能是否成立。

---

## 4.3 Block C: `proc_hooks` 完整恢复与稳定

相关文件：

- [module/kernel/proc_hooks.c](F:\strange_env\module\kernel\proc_hooks.c)

### 目标

把 `/proc` 侧隐藏从“只稳定一部分”推进到“至少关键检查面可用”。

### 当前状态

已实现或部分实现：

- `m_show` / `m_show.15654` 过滤自身模块
- `vfs_read` 过滤 `cmdline`、`status`、`maps` 的逻辑骨架

当前问题：

- `vfs_read` hook 因稳定性问题被临时禁用
- `m_show` 双符号路径还没完全确认实际使用者
- `/proc/self/maps` 的过滤条件还很弱，目前仅按固定字符串处理

### 必做任务

- 确认 `/proc/modules` 实际走哪个 `m_show`
- 验证当前 `g_self_module` 比较法是否可靠
- 恢复 `vfs_read` hook，并解决递归、内核缓冲区地址、路径识别等问题
- 检查对 `/proc/cmdline`、`/proc/self/status`、`/proc/self/maps` 的输出改写是否足够稳妥

### 关键难点

- `vfs_read` 是高风险入口，容易出现递归、非用户缓冲区、不同调用上下文问题
- 文件名匹配只看 `d_name.name`，可能误判或漏判
- `maps` 中 trampoline 映射的实际表现未被最终确认

### 建议的推进顺序

1. 只保留 `m_show` 路径，确认模块隐藏稳定
2. 单独恢复 `status` 过滤
3. 单独恢复 `cmdline` 过滤
4. 最后处理 `maps` 过滤

### 完成标准

- `/proc/modules` 看不到自身
- 目标 UID 读取 `cmdline` / `status` / `maps` 时得到预期结果
- 非目标 UID 不受影响
- 不出现递归或异步 crash

### 风险等级

**高**

这是 ACE/自检面里最容易被碰到的检测层之一。

---

## 4.4 Block D: 模块自隐藏闭环

相关文件：

- [module/kernel/main.c](F:\strange_env\module\kernel\main.c)
- [docs/dev_constraints.md](F:\strange_env\docs\dev_constraints.md)

### 目标

把“理论上可摘链表 + 已有代码骨架”推进到“模块自隐藏的行为被证实稳定成立”。

### 当前状态

- `module_hide()` 已实现，但当前 `mod_init()` 没有真正调用
- 已有 `module_mutex` + `kobject_del()` 的思路
- 文档承认这一块仍需验证

### 必做任务

- 确认 `THIS_MODULE->list` 在目标设备内核上仍可安全操作
- 确认 `module_mutex` 获取和持锁流程无误
- 决定 `module_hide()` 的调用时机
- 验证摘链后卸载路径是否仍可控，或明确声明不可卸载

### 必须回答的问题

- 如果模块已从链表摘除，`rmmod` 是否还可用
- `proc_hooks` 自身已能过滤 `/proc/modules`，是否还需要物理摘链
- `kobject_del()` 后是否引入其他异常副作用

### 完成标准

- `lsmod`、`/proc/modules`、`/sys/module` 三处行为都清楚可解释
- 自隐藏逻辑不引发加载后异常
- 卸载策略有明确定义

### 风险等级

**中高**

它不是最先要修的，但是真正要做“隐蔽性”时绕不过去。

---

## 4.5 Block E: manager / userspace 最小可用闭环

相关文件：

- [module/kernel/comm.c](F:\strange_env\module\kernel\comm.c)
- [module/include/comm_protocol.h](F:\strange_env\module\include\comm_protocol.h)
- [module/userspace](F:\strange_env\module\userspace)

### 目标

让项目至少具备一个真正可用的控制面，而不是只靠手工 patch/静态列表测试。

### 当前状态

- 内核侧通过 hook `__arm64_sys_reboot` 建立 trigger 的思路已写好
- 匿名 inode fd + ioctl 接口已有骨架
- 但 `userspace/` 基本还是空的
- 部分 ioctl 仍是占位实现，比如路径动态增删

### 最小闭环建议

至少实现以下 3 件事：

- userspace 触发一次 trigger，拿到 fd
- 通过 ioctl 添加/删除目标 UID
- 查询当前状态并验证 UID 策略生效

### 必做任务

- 明确 trigger 调用方式和安全边界
- 写一个最小 manager/CLI 工具
- 补通 `GET_STATUS`
- 根据需要决定是否先不做动态路径管理

### 完成标准

- 不改内核源码即可从用户态完成 UID 注册
- 可观察到 UID 注册前后 hook 行为差异
- 通信链路错误能被 userspace 感知

### 风险等级

**中**

它不是稳定性的核心，但它决定项目能不能进入“可操作”状态。

---

## 4.6 Block F: `prop_spoof` 路线定型

相关文件：

- [module/kernel/prop_spoof.c](F:\strange_env\module\kernel\prop_spoof.c)
- [docs/arch_design.md](F:\strange_env\docs\arch_design.md)

### 目标

明确属性伪造到底走哪条路，并停止让这一块长期停留在“注释里有方案、代码里是 stub”的状态。

### 当前状态

- 目前只 hook 了 `security_bprm_committed_creds`
- 真正的注入逻辑 `try_inject_preload()` 还是空壳
- 文档里提出过内核注入、LD_PRELOAD、manager 配合等多条路线

### 需要先做的决策

三条路线至少要选一条作为主线：

- 路线 1：内核侧直接做进程注入
- 路线 2：内核只做事件/标记，真正注入由 manager 守护进程完成
- 路线 3：暂缓属性伪造，把其降级为未来工作

### 我的判断

若目标是先把项目做到稳定可用，建议：

- 近期主线不要把重心放在 `prop_spoof`
- 先把它明确标为“二阶段功能”
- 只保留不会影响稳定性的最小骨架

### 完成标准

以下两种状态都算“完成”，关键是不要悬空：

- 要么做出一个真正可验证的最小实现
- 要么正式降级并写入路线图，不再把它当当前里程碑阻塞项

### 风险等级

**中高**

功能价值高，但不应在当前阶段挤占主线稳定性收敛资源。

---

## 4.7 Block G: 测试与调试体系补齐

相关文件：

- [module/tests/verify_phase1/verify_phase1.c](F:\strange_env\module\tests\verify_phase1\verify_phase1.c)
- [docs/logs/test_log.md](F:\strange_env\docs\logs\test_log.md)
- [docs/logs/last_kmsg.txt](F:\strange_env\docs\logs\last_kmsg.txt)

### 目标

把当前“有一些测试记录”推进成“每次改动都能按固定顺序验证”的调试与回归体系。

### 当前缺口

- 缺按模块维度的回归清单
- 缺按 hook 点维度的单项验证顺序
- 缺结果模板，导致日志容易只记结论、不记现场

### 建议新增的测试维度

#### 构建层

- 模块主工程编译
- 独立验证模块编译
- 符号解析初始化

#### 加载层

- `insmod` 成功
- `dmesg` 中各组件 init 结果
- 空载长时间稳定性

#### 功能层

- 单 hook 点验证
- 多 hook 点组合验证
- 非目标 UID 直通验证
- 目标 UID 过滤验证

#### 崩溃定位层

- 记录加载时间
- 记录崩溃大致延迟
- 拉取 `last_kmsg`
- 标出最近一次修改点

### 完成标准

- 每次改动后有固定验证流程
- 日志能回溯“哪次改动引入了哪类问题”
- 从“感觉不稳”变成“能定位是哪个 block 不稳”

### 风险等级

**高**

这个项目的时间消耗主要来自调试回合，没有测试框架就很难收敛。

---

## 4.8 Block H: 文档、状态同步与收尾整理

相关文件：

- [README.md](F:\strange_env\README.md)
- [STRUCTURE.md](F:\strange_env\STRUCTURE.md)
- [docs/project_overview.md](F:\strange_env\docs\project_overview.md)
- [docs/dev_constraints.md](F:\strange_env\docs\dev_constraints.md)

### 目标

避免项目进入“代码、注释、日志、handover 四份状态各说各话”的失控状态。

### 当前明显问题

- `hook_engine` 的关键结论在文档和源码间冲突
- 测试日志中的一些结论和当前代码不完全同步
- 部分文档仍保留阶段性判断，但没有标“已过期”

### 必做任务

- 统一一份“当前事实状态”
- 标记哪些文档是历史记录，哪些是当前基线
- 在每轮关键修复后同步更新

### 建议产物

- 一份当前状态总览
- 一份测试矩阵
- 一份问题清单
- 一份阶段目标定义

### 完成标准

- 新接手的人能区分“历史结论”和“当前结论”
- 不需要反复翻多份文档才能知道当前优先级

### 风险等级

**中**

不是技术难点，但会直接影响推进效率。

---

## 5. 优先级排序

建议按下面顺序推进：

### P0: 必须先收敛

- Block A: `hook_engine` 稳定性收敛
- Block B: `fs_hooks` 真机逐点验证
- Block C: `proc_hooks` 完整恢复与稳定

### P1: 主线能力闭环

- Block D: 模块自隐藏闭环
- Block E: manager / userspace 最小可用闭环
- Block G: 测试与调试体系补齐

### P2: 可延后但需定性

- Block F: `prop_spoof` 路线定型
- Block H: 文档、状态同步与收尾整理

说明：

- `Block G` 虽然不是功能模块，但应尽早插入，不建议等到最后
- `Block F` 功能吸引力大，但不建议抢占 P0 的资源

---

## 6. 依赖关系

建议把依赖关系理解成下面这张简化图：

```text
hook_engine 稳定
    ↓
fs_hooks / proc_hooks 单点可测
    ↓
模块隐藏与最小 userspace 闭环
    ↓
更复杂的 /proc 过滤、动态配置、属性伪造
    ↓
系统化回归与收尾
```

几个关键依赖：

- `hook_engine` 不稳，其他 hook 结论都不可信
- 没有 userspace 最小闭环，UID 过滤只能靠静态代码/手工验证，效率很低
- 没有测试体系，任何“修好了”都可能只是偶然

---

## 7. 建议的里程碑

### Milestone 1: 核心稳定

定义：

- `hook_engine` 结论统一
- 至少 1 个 `fs_hook` 单点稳定
- `/proc/modules` 过滤稳定
- 长时间运行无 crash

### Milestone 2: 主线闭环

定义：

- 4 个主要 `fs_hook` 验证完成
- `/proc` 关键过滤恢复
- userspace 可注册 UID
- 非目标 UID 直通、目标 UID 生效

### Milestone 3: 准交付

定义：

- 模块自隐藏方案定型
- 回归流程固定
- 文档同步完成
- `prop_spoof` 明确进入本期或下期

---

## 8. 预计工期

这里按“已有代码基础、但真机验证成本较高”来估计。

### 乐观情况

- `3 ~ 5 天`

前提：

- `hook_engine` 的主问题能较快定位并一次收敛
- 真机日志获取顺畅
- hook 点签名没有出现大面积偏差

### 中性情况

- `1 ~ 2 周`

前提：

- 需要经历数轮“改 trampoline / 单点验证 / 拉 crash log / 再改”
- `vfs_read` 和模块自隐藏需要单独调试
- manager 最小闭环一并补上

### 保守情况

- `2 ~ 4 周`

适用场景：

- PAC/BTI 处理结论反复
- 目标函数签名存在设备差异
- `vfs_read` 与属性伪造带来额外不稳定因素

---

## 9. Token 预算建议

如果后续主要通过本对话协作推进，建议按阶段预估 token 消耗：

### 阶段 1: 分析与方案收敛

- `8 万 ~ 15 万 token`

内容：

- 读代码
- 读日志
- 统一执行流
- 拆方案

### 阶段 2: 核心修复与验证

- `15 万 ~ 35 万 token`

内容：

- 改 `hook_engine`
- 改 `fs_hooks` / `proc_hooks`
- 对 crash 做多轮定位
- 同步文档

### 阶段 3: 闭环与收尾

- `30 万 ~ 80 万 token`

内容：

- userspace 最小工具
- 测试矩阵
- 模块隐藏收尾
- 文档清理
- 若纳入 `prop_spoof`，预算还会继续增加

说明：

- 这个项目的 token 消耗主要由“调试回合数”决定，不是由“总代码量”决定
- 每多一轮真实设备 crash 分析，消耗都会明显上升

---

## 10. 最推荐的下一步

如果接下来继续推进，我建议严格按这个顺序走：

1. 先把 `hook_engine` 的 PAC/BTI/PACIASP 结论统一
2. 只开一个 `fs_hook` 做长稳验证
3. 再逐个恢复剩余 `fs_hook`
4. 单独恢复 `proc_hooks` 里的 `vfs_read`
5. 补 userspace 最小闭环
6. 最后再决定 `prop_spoof` 是否进入当前周期

---

## 11. 一句话结论

这个项目已经过了“从零搭骨架”的阶段，但还没过“把核心 hook 在真实设备上跑稳”的阶段。剩下的工作不是零碎收尾，而是一次典型的“稳定性收敛 + 功能闭环 + 测试体系补齐”过程，其中 `hook_engine` 是绝对第一优先级。

