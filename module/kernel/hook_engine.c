// SPDX-License-Identifier: GPL-2.0

#include <linux/kernel.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/vmalloc.h>
#include <asm/cacheflush.h>
#include <asm/insn.h>

#include "../include/hook_engine.h"
#include "../include/sym_resolver.h"

/*
 * ARM64 Inline Hook 引擎 v2
 *
 * 已确认的硬件/内核约束（2026-04-20 设备验证）：
 *   CONFIG_ARM64_BTI_KERNEL=y       — 实际探测所有目标函数头部为 PACIASP(0xD503233F)，非 BTI
 *                                     detect_bti() 对所有目标返回 false，patch_offset=0
 *   CONFIG_ARM64_PTR_AUTH_KERNEL=y  — 实际已启用（之前文档有误）；函数头 PACIASP 被 patch 覆盖安全：
 *                                     跳转在入口前，PAC 未签名；trampoline 保存原始 PACIASP 并执行，安全
 *   CONFIG_SHADOW_CALL_STACK=y      — x18 为 SCS 指针，trampoline 严禁修改
 *   CONFIG_STRICT_MODULE_RWX=y      — 代码页不可直接写，需 set_memory_rw（已确认可用）
 *   CONFIG_CFI_CLANG=y              — 只用 prologue patch，不替换函数指针
 *   CONFIG_LTO_CLANG=y              — hook 目标可能被内联，安装前必须验证符号非零
 *
 * Patch 布局（无 BTI 头，从偏移 0 开始）：
 *
 *   target+0:  LDR X16, #8     ; 0x58000050  从 target+8 读 64 位地址
 *   target+4:  BR  X16         ; 0xD61F0200
 *   target+8:  .quad replacement_addr        ; 覆盖原第 3、4 条指令
 *
 * Patch 布局（有 BTI 头，从偏移 +4 开始保留 BTI）：
 *
 *   target+0:  BTI c/j/jc      ; 保留原 BTI，BR 可合法跳入
 *   target+4:  LDR X16, #8     ; 0x58000050  从 target+12 读地址
 *   target+8:  BR  X16         ; 0xD61F0200
 *   target+12: .quad replacement_addr        ; 覆盖原第 4、5 条指令
 *
 * LDR X16, #8 偏移说明（V3 已验证）：
 *   偏移值相对 LDR 自身 PC，即读取地址 = LDR_PC + 8
 *   无 BTI：LDR 在 target+0，读 target+8      ✓
 *   有 BTI：LDR 在 target+4，读 target+12     ✓
 *   编码不变，均为 0x58000050
 *
 * Trampoline 布局（v3 BTI-safe）：
 *   [0]            BTI j          — BR X16 跳入（patch），需要 BTI j
 *   [4]            B hook_func    — 直接跳到 hook 函数（直接分支，无 BTI 要求）
 *   [8]            BTI c          — hook 用 BLR 调 orig，需要 BTI c
 *   [12..12+N-1]   原始指令        — N=copy_len（最多 20B）
 *   [12+N]         LDR X16, #8   — 跳回原函数
 *   [12+N+4]       BR  X16
 *   [12+N+8]       .quad ret_addr
 * 总计：12 + 20 + 16 = 48B，对齐到 64B
 *
 * 关键改进：patch 写的 .quad 地址 = trampoline+0（BTI j），不是 hook 函数地址。
 * hook 函数无需以 BTI j 开头，消除 BTI fault 根因。
 */

/* ARM64 指令编码常量 */
#define INSN_LDR_X16_PC8   0x58000050U  /* LDR X16, #8  */
#define INSN_LDR_X30_PC8   0x580000DEU  /* LDR X30, #8  (LR) */
#define INSN_BR_X16        0xD61F0200U  /* BR  X16      */
#define INSN_RET           0xD65F03C0U  /* RET          (RET X30) */
#define INSN_BTI_C         0xD503245FU  /* BTI c        */
#define INSN_BTI_J         0xD503249FU  /* BTI j        */
#define INSN_BTI_JC        0xD50324DFU  /* BTI jc       */
#define INSN_NOP           0xD503201FU  /* NOP          */

/* patch 覆盖字节数（不含 BTI / 含 BTI） */
#define PATCH_BYTES_NO_BTI  16   /* LDR(4) + BR(4) + addr(8) */
#define PATCH_BYTES_BTI     20   /* BTI(4) + LDR(4) + BR(4) + addr(8) */

/*
 * trampoline 布局（v3，BTI 安全）：
 *
 *   [0]             BTI j          — patch 用 BR X16 跳入，需要 BTI j（4B）
 *   [4]             B hook_func    — 直接跳转到 hook 函数（4B，无 BTI 要求）
 *   [8]             BTI c          — hook 用 BLR 调 orig，需要 BTI c（4B）
 *   [12..12+copy_len-1] 原始指令   — 最多 20B
 *   [12+copy_len]   LDR X16, #8   — 返回 stub（8B）
 *   [12+copy_len+4] BR  X16
 *   [12+copy_len+8] .quad ret_addr — 8B
 *
 * 总计：12 + 20 + 16 = 48B，对齐到 64B
 *
 * 关键：patch 写的 .quad 地址 = trampoline+0（BTI j 入口），
 * 不是直接写 hook 函数地址。这样 hook 函数无需以 BTI j 开头。
 *
 * TRAMPOLINE_CODE_OFFSET = 8（见 hook_engine.h）：
 * hook 函数调用 orig 时用 (trampoline + 8)，BLR 落在 BTI c 上，合法。
 */
#define TRAMPOLINE_BTI_PREFIX  4    /* trampoline 头部 [BTI j + B hook] 各4字节，共8B；BTI j 自身4B */
#define TRAMPOLINE_ENTRY_SIZE  8    /* BTI j(4) + B hook_func(4) = 8B 的跳入入口区域 */
#define TRAMPOLINE_ORIG_OFFSET 12   /* 原始指令从 offset 12 开始（BTI j + B + BTI c = 12B） */
#define TRAMPOLINE_SIZE        64

/* module_alloc allocates executable memory in the module address range */
typedef void *(*module_alloc_fn_t)(unsigned long size);
typedef void  (*module_memfree_fn_t)(void *module_region);

static module_alloc_fn_t   g_module_alloc;
static module_memfree_fn_t g_module_memfree;

typedef int (*patch_text_t)(void *addrs[], u32 insns[], int cnt);
typedef int (*set_memory_x_t)(unsigned long addr, int numpages);
typedef int (*set_memory_nx_t)(unsigned long addr, int numpages);

static patch_text_t    g_patch_text;
static set_memory_x_t  g_set_memory_x;
static set_memory_nx_t g_set_memory_nx;
static bool            g_syms_ready;

static int __nocfi resolve_engine_syms(void)
{
    if (g_syms_ready)
        return 0;

    g_patch_text     = (patch_text_t)sym_resolve("aarch64_insn_patch_text");
    g_module_alloc   = (module_alloc_fn_t)sym_resolve("module_alloc");
    g_module_memfree = (module_memfree_fn_t)sym_resolve("module_memfree");
    g_set_memory_x   = (set_memory_x_t)sym_resolve("set_memory_x");
    g_set_memory_nx  = (set_memory_nx_t)sym_resolve("set_memory_nx");

    if (!g_patch_text || !g_module_alloc || !g_module_memfree) {
        pr_err("hook_engine: required symbols missing"
               " patch=%px alloc=%px free=%px\n",
               g_patch_text, g_module_alloc, g_module_memfree);
        return -ENOENT;
    }

    g_syms_ready = true;
    return 0;
}

/* ---------- BTI 探测 ---------- */

static bool insn_is_bti(u32 insn)
{
    return insn == INSN_BTI_C ||
           insn == INSN_BTI_J ||
           insn == INSN_BTI_JC;
}

/*
 * 探测目标函数头部是否有 BTI 指令。
 * 返回 true 表示第一条是 BTI，patch 需从 +4 开始。
 */
static bool detect_bti(void *target)
{
    u32 first = *(u32 *)target;
    return insn_is_bti(first);
}

/* ---------- 内存写入工具 ---------- */

/*
 * 写 8 字节地址到内核代码页，使用 aarch64_insn_patch_text（内部处理权限）。
 * addr 必须 4 字节对齐。写为两个连续的 u32 word。
 */
static int __nocfi write_u64_to_page(void *addr, u64 val)
{
    u32 lo = (u32)(val & 0xFFFFFFFFU);
    u32 hi = (u32)(val >> 32);
    void *addrs[2] = { addr, (u8 *)addr + 4 };
    u32   words[2] = { lo, hi };
    return g_patch_text(addrs, words, 2);
}

/*
 * 恢复原始字节到内核代码页（unhook 用）。
 * orig_bytes 保证 4 字节对齐，len 最多 20 字节（5 条指令）。
 */
static int __nocfi write_orig_to_page(void *addr, const u8 *src, int len)
{
    void *addrs[5];
    u32   words[5];
    int cnt = len / 4;
    int i;

    if (len % 4 || cnt > 5)
        return -EINVAL;

    for (i = 0; i < cnt; i++) {
        addrs[i] = (u8 *)addr + i * 4;
        memcpy(&words[i], src + i * 4, 4);
    }
    return g_patch_text(addrs, words, cnt);
}

/* ---------- hook_install ---------- */

int __nocfi hook_install(struct hook_entry *entry)
{
    bool   has_bti;
    int    patch_offset;
    int    patch_bytes;
    int    copy_len;
    u8    *tramp;
    int    ret;

    if (!entry->target || !entry->replacement)
        return -EINVAL;
    if (entry->installed)
        return -EBUSY;

    ret = resolve_engine_syms();
    if (ret)
        return ret;

    /* BTI 探测 */
    has_bti      = detect_bti(entry->target);
    patch_offset = has_bti ? 4 : 0;
    patch_bytes  = has_bti ? PATCH_BYTES_BTI : PATCH_BYTES_NO_BTI;
    copy_len     = patch_bytes;  /* 保存全部被覆盖字节，含 BTI（若有） */

    if (copy_len > sizeof(entry->orig_bytes)) {
        pr_err("hook_engine: orig_bytes too small (%d > %zu)\n",
               copy_len, sizeof(entry->orig_bytes));
        return -EINVAL;
    }

    /* 保存原始字节 */
    memcpy(entry->orig_bytes, entry->target, copy_len);
    entry->orig_len = copy_len;

    /* Allocate executable trampoline via module_alloc (already executable, no set_memory_x needed) */
    tramp = g_module_alloc(TRAMPOLINE_SIZE);
    if (!tramp)
        return -ENOMEM;
    entry->trampoline = tramp;

    /*
     * 构建 trampoline（v3 BTI-safe 布局）：
     *
     *   [0]                    BTI j          — BR X16 跳入需要 BTI j
     *   [4]                    B hook_func    — 直接跳转到 hook 函数
     *   [8]                    BTI c          — BLR 调 orig 时需要 BTI c
     *   [12 .. 12+copy_len-1]  原始指令        — 含 BTI（若有）
     *   [12+copy_len]          LDR X16, #8
     *   [12+copy_len+4]        BR  X16
     *   [12+copy_len+8]        .quad ret_addr
     *
     * B hook_func 编码：offset = (hook_func - (tramp+4)) >> 2，26位有符号立即数
     * module_alloc 保证与其他模块地址相近（±128MB），B 范围足够。
     */
    {
        s64 b_off = (s64)((u8 *)entry->replacement - (tramp + 4));
        u32 b_insn;

        /* B 指令：26位有符号立即数（单位：指令，4字节），范围 ±128MB */
        if (b_off > (s64)0x7FFFFFC || b_off < -(s64)0x8000000) {
            pr_err("hook_engine: hook_func too far for B insn (off=%lld)\n",
                   (long long)b_off);
            g_module_memfree(tramp);
            entry->trampoline = NULL;
            return -ERANGE;
        }
        b_insn = 0x14000000U | (u32)(((s32)(b_off / 4)) & 0x3FFFFFF);

        *(u32 *)(tramp + 0) = INSN_BTI_J;    /* BTI j：patch BR X16 的合法目标 */
        *(u32 *)(tramp + 4) = b_insn;         /* B hook_func */
        *(u32 *)(tramp + 8) = INSN_BTI_C;    /* BTI c：orig 调用的合法入口 */
        memcpy(tramp + TRAMPOLINE_ORIG_OFFSET, entry->orig_bytes, copy_len);
    }

    {
        u8 *stub = tramp + TRAMPOLINE_ORIG_OFFSET + copy_len;
        u64 ret_a = (u64)((u8 *)entry->target + copy_len);
        /*
         * 使用 LDR X30, #8; RET 而非 LDR X16, #8; BR X16。
         * RET 不是间接分支，无 BTI 要求（BR 需要目标有 BTI j，mid-function 没有）。
         */
        *(u32 *)(stub + 0) = INSN_LDR_X30_PC8;
        *(u32 *)(stub + 4) = INSN_RET;
        memcpy(stub + 8, &ret_a, sizeof(ret_a));
    }

    flush_icache_range((unsigned long)tramp,
                       (unsigned long)tramp + TRAMPOLINE_SIZE);

    /* Make trampoline executable (required with CONFIG_STRICT_MODULE_RWX=y) */
    if (g_set_memory_x) {
        ret = g_set_memory_x((unsigned long)tramp, 1);
        if (ret) {
            pr_err("hook_engine: set_memory_x failed: %d\n", ret);
            goto err_restore;
        }
    }

    /*
     * Patch 目标函数：
     * .quad 地址写 trampoline+0（BTI j 入口），而不是 hook 函数地址。
     * 这样 BR X16 落在 BTI j 上，合法；BTI j 后的 B 直接跳到 hook 函数。
     *
     * 无 BTI 情况（patch_offset=0）：
     *   target+0:  LDR X16, #8    写指令
     *   target+4:  BR  X16        写指令
     *   target+8:  trampoline+0   写 8 字节地址
     *
     * 有 BTI 情况（patch_offset=4，保留 target+0 的 BTI）：
     *   target+0:  BTI c          不动
     *   target+4:  LDR X16, #8   写指令
     *   target+8:  BR  X16       写指令
     *   target+12: trampoline+0  写 8 字节地址
     */
    {
        u8   *ldr_addr  = (u8 *)entry->target + patch_offset;
        u8   *data_addr = ldr_addr + 8;
        u64   tramp_entry = (u64)tramp;   /* trampoline+0 = BTI j 入口 */

        /* Write trampoline entry address FIRST */
        ret = write_u64_to_page(data_addr, (u64)tramp_entry);
        if (ret) goto err_restore;

        /* Patch LDR + BR atomically */
        {
            void *addrs[2] = { ldr_addr, ldr_addr + 4 };
            u32   insns[2] = { INSN_LDR_X16_PC8, INSN_BR_X16 };
            ret = g_patch_text(addrs, insns, 2);
        }
        if (ret) goto err_restore;
    }

    entry->installed = true;
    return 0;

err_restore:
    write_orig_to_page(entry->target, entry->orig_bytes, copy_len);
    g_module_memfree(tramp);
    entry->trampoline = NULL;
    return ret;
}

/* ---------- hook_uninstall ---------- */

int __nocfi hook_uninstall(struct hook_entry *entry)
{
    int ret;

    if (!entry->installed)
        return 0;

    ret = write_orig_to_page(entry->target,
                              entry->orig_bytes,
                              entry->orig_len);

    g_module_memfree(entry->trampoline);
    entry->trampoline = NULL;
    entry->installed  = false;
    return ret;
}
