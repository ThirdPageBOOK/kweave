# kweave 消化指南

目标：能独立写出项目中所有核心模块。

---

## 第一层：机制理解

不要背代码，要能清晰回答以下问题。

### Inline Hook 本质

```
原函数入口
  ↓ patch（BR X16 → .quad tramp_addr）
trampoline
  ├─ [+0]  BTI j        ← BR X16 的合法目标
  ├─ [+4]  B hook_func  ← 跳到你的 hook 函数
  ├─ [+8]  BTI c        ← hook 函数 BLR 调用 orig 时的目标（TRAMPOLINE_CODE_OFFSET=8）
  ├─ [+12] orig_bytes   ← 被覆盖的原始指令
  └─ [end] LDR X30,#8  ← return stub：加载返回地址
           RET          ← 跳回原函数 patch 之后
           .quad target+copy_len
```

**问题自测**：
1. 为什么入口是 `BTI j` 而不是 `BTI c`？
2. 为什么 return stub 用 `LDR X30 + RET` 而不是 `LDR X16 + BR X16`？
3. `TRAMPOLINE_CODE_OFFSET = 8` 的含义是什么？

---

### 各安全特性对应的设计决策

| 特性 | 限制 | 正确做法 |
|------|------|----------|
| STRICT_MODULE_RWX | module_alloc 返回 RW，不可执行 | 写完后 `set_memory_x(tramp, 1)` |
| 内核文本页保护 | `set_memory_rw` 对 .text 返回 -EINVAL | 用 `aarch64_insn_patch_text` |
| CFI_CLANG | 函数指针间接调用 type-hash 检查 | 所有间接调用相关函数加 `__nocfi` |
| BTI（BR via X16） | 目标必须有 `BTI j` | trampoline+0 放 `BTI j` |
| BTI（return stub） | `BR X16` 跳原函数中部无 BTI j | 改用 `LDR X30 + RET`（RET 豁免 BTI） |
| PAC（PACIASP） | 直接在 trampoline 中执行会签名错误 | patch 从 +4 开始，保留原 PACIASP（坑6，待实现） |
| SCS（X18） | X18 是 Shadow Call Stack 指针 | trampoline 中严禁修改 X18 |

---

## 第二层：徒手重写顺序

关掉源码，按顺序从头写，写完再对比。

### Step 1：`sym_resolver.c`（热身）

目标：封装 `kallsyms_lookup_name` 的解析。

需要记住的点：
- `kallsyms_lookup_name` 本身需要先解析（鸡蛋问题，用 `kprobe` 或 exported symbol 获取）
- 调用动态函数指针的函数必须加 `__nocfi`

### Step 2：`hook_engine.c` — trampoline 布局（核心）

先不写代码，画出 trampoline 的内存布局（字节偏移 + 每条指令的编码 + 原因）。

指令编码备忘：
```
BTI j        = 0xD503245F
BTI c        = 0xD503249F
B <offset>   = 0x14000000 | (offset >> 2)  // offset 相对当前 PC，单位字节
LDR X30, #8 = 0x580000DE  // Rt=30, imm19=2, offset=+8
RET          = 0xD65F03C0
```

patch 写入（16字节，覆盖原函数前4条指令）：
```
LDR X16, #8   // 0x58000050: 加载 tramp 地址到 X16
BR  X16       // 0xD61F0200: 跳转
.quad tramp_addr
```

### Step 3：`hook_engine.c` — patch/unpatch 流程

- `hook_install`：分配 trampoline → 写 trampoline → `set_memory_x` → `patch_text` 写原函数入口
- `hook_uninstall`：用保存的 orig_bytes 通过 `patch_text` 还原原函数入口

### Step 4：任意一个 `fs_hooks.c` 中的 hook

选 `hook_openat2`，写出：
- 函数签名（匹配原函数，加 `__nocfi`）
- 调用 orig 的方式（通过 trampoline+8 的 BTI c 入口，用 BLR）
- hook 逻辑（路径过滤 / 拦截）

---

## 第三层：坑6 自己解决（综合练习）

这是目前唯一未完成的 bug，根因清晰，方向明确。

**任务**：实现 PACIASP 处理，让 kweave 在 GKI 5.10 上稳定运行。

**需要实现**：

```c
// 检测函数头是否为 PACIASP
static bool detect_paciasp(u32 *target) {
    return target[0] == 0xD503233F;
}
```

**trampoline 布局调整**（当检测到 PACIASP 时）：

```
patch 从 target+4 开始（保留 target+0 的 PACIASP）
trampoline orig 区域：
  ├─ 手动写一条 PACIASP  ← 让 hook via BLR 时 LR 被正确签名
  └─ orig_bytes 从 target+4 开始（不含原 PACIASP）
返回地址 = target + 4 + copy_len（不含 PACIASP 的长度）
```

**验证方式**：insmod 后持续运行超过 130 秒不 crash。

---

## 自测检查点

在开始写代码之前，能否徒手回答：

1. 为什么 `vmalloc()` 分配的内存不能直接当 trampoline 用？
2. `aarch64_insn_patch_text` 内部做了什么让它能写内核文本页？
3. CFI 的检查发生在哪个阶段（编译期/运行期）？为什么 `__nocfi` 能绕过？
4. BTI j 和 BTI c 的区别是什么？什么跳转指令需要 BTI j？
5. 为什么 PACIASP 不能直接复制到 trampoline 里执行？

全部能回答 → 直接开始 Step 1。
有卡壳的 → 回去看踩坑链对应的条目。
