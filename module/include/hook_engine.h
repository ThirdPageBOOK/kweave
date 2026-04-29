#pragma once

#include <linux/types.h>

/*
 * ARM64 Inline Hook 引擎
 *
 * 约束（已从设备确认）：
 *   - CONFIG_ARM64_BTI_KERNEL=y   → prologue patch 前探测 BTI 头，有则从 +4 patch
 *   - CONFIG_ARM64_PTR_AUTH_KERNEL=y → 已启用；目标函数头为 PACIASP，覆盖安全：
 *                                     hook 在 PAC 签名执行前跳走；trampoline 备份 PACIASP 并执行
 *   - CONFIG_CFI_CLANG=y          → 禁止函数指针替换，只用 prologue patch
 *   - CONFIG_SHADOW_CALL_STACK=y  → trampoline 严禁修改 x18
 *   - CONFIG_STRICT_MODULE_RWX=y  → 写代码页前 set_memory_rw（已确认可用）
 *   - CONFIG_LTO_CLANG=y          → hook 前验证符号地址非零
 */

/* hook 描述符，调用方持有并用于 unhook */
struct hook_entry {
    void        *target;            /* 被 hook 的函数地址 */
    void        *replacement;       /* 替换函数地址 */
    void        *trampoline;        /* 分配的 trampoline 内存（含 BTI c 前缀） */
    u8           orig_bytes[24];    /* 保存的原始指令：无 BTI=16B，有 BTI=20B，留余量 */
    unsigned int orig_len;          /* 实际保存的字节数 */
    bool         installed;
};

/*
 * 安装 inline hook
 * @entry: 调用方分配的 hook_entry，target/replacement 必须预先填好
 * 返回 0 成功，负数 errno 失败
 */
int hook_install(struct hook_entry *entry);

/*
 * 卸载 inline hook，恢复原始指令
 */
int hook_uninstall(struct hook_entry *entry);

/*
 * Trampoline layout (v3, BTI-safe):
 *
 *   [0]  BTI j         — patch uses BR X16, which requires BTI j at target
 *   [4]  B hook_func   — tail-jump to the actual hook function (direct branch,
 *                        no BTI requirement on destination)
 *   [8]  BTI c         — hook calls orig via BLR, which requires BTI c
 *   [12] orig_bytes    — copy of overwritten instructions
 *   [..] LDR;BR;.quad  — return jump back into original function
 *
 * TRAMPOLINE_CODE_OFFSET = 8: hook functions call orig as:
 *   orig = (fn_t)(trampoline + TRAMPOLINE_CODE_OFFSET)
 * BLR to offset 8 lands on BTI c — legal indirect-call landing pad.
 *
 * The patch target (.quad) now points to trampoline+0 (BTI j entry),
 * NOT directly to the hook function.  This removes any BTI requirement
 * on hook function entries themselves.
 */
#define TRAMPOLINE_CODE_OFFSET  8

#define CALL_ORIGINAL(entry, ret_type, ...) \
    ((ret_type (*)(...))(                   \
        (u8 *)((entry)->trampoline) + TRAMPOLINE_CODE_OFFSET \
    ))(__VA_ARGS__)
