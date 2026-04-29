// SPDX-License-Identifier: GPL-2.0

#include <linux/binfmts.h>
#include <linux/fs.h>
#include <linux/mman.h>
#include <linux/sched.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/uaccess.h>

#include "../include/hook_engine.h"
#include "../include/sym_resolver.h"
#include "../include/uid_table.h"

/*
 * Phase 5: 属性伪造
 *
 * 属性系统架构（Android 15）：
 *   - 属性存储在 /dev/__properties__/ 下的共享内存文件（per-SELinux-context）
 *   - 进程通过 mmap 映射这些文件后直接读取，不经过内核 syscall
 *   - bionic 的 __system_property_read_callback 读取映射内存返回属性值
 *
 * 因此内核层无法直接拦截属性读取，必须在目标进程内部 hook。
 *
 * 方案：hook security_bprm_committed_creds（exec 完成后调用）
 *   - 目标 UID 的进程 exec 时，向其内存注入 prop_spoof.so
 *   - prop_spoof.so 在进程内 hook __system_property_read_callback
 *   - 对特定属性键返回伪造值
 *
 * 注入机制：
 *   kernel 侧：在 exec 完成后，通过修改进程 auxv 或预加载 so 路径实现注入
 *   需验证：Android 15 是否仍支持 LD_PRELOAD 对 app 进程生效
 *   备用方案：修改 /proc/<pid>/mem 直接写入注入代码（需要额外权限）
 *
 * 当前实现：内核侧记录需要注入的 UID，提供查询接口供 manager 守护进程使用
 * manager 守护进程监听进程创建事件后完成实际注入
 */

/* ---------- LD_PRELOAD 注入路径 ---------- */

/*
 * 注入 so 的存放路径（不含已知 root 工具关键词）
 * 需验证：该路径是否可被 zygote fork 出的进程访问
 * 需验证：Android 15 是否对 app 进程屏蔽 LD_PRELOAD
 */
#define INJECT_SO_PATH  "/system/lib64/libandroid_internal_ext.so"

/* ---------- security_bprm_committed_creds hook ---------- */

/*
 * security_bprm_committed_creds 签名：
 *   void security_bprm_committed_creds(struct linux_binprm *bprm)
 * 在 exec 成功、新进程凭证已生效后调用，此时可以安全操作新进程地址空间。
 *
 * 需验证：GKI 5.10 + Android 15 中该函数是否在 app 进程 exec 路径上被调用
 */
typedef void (*orig_bprm_committed_t)(struct linux_binprm *bprm);

static struct hook_entry g_hook_bprm;

/*
 * 向目标进程写入 LD_PRELOAD 环境变量
 *
 * 需验证：
 *   1. linux_binprm->envp 在 GKI 5.10 中的访问方式
 *   2. Android 15 的 linker 是否对 isolated process 屏蔽 LD_PRELOAD
 *   3. 在 committed_creds 时是否已经可以写 envp
 *
 * 当前状态：接口骨架，核心注入逻辑标注"需验证"后实现
 */
static void try_inject_preload(struct linux_binprm *bprm)
{
    /*
     * STUB: property spoofing via LD_PRELOAD injection.
     *
     * Path A (envp patch): modify bprm->envc/p to append LD_PRELOAD on user stack.
     * Path B (manager daemon): monitor exec events via netlink, write to
     *   /proc/<pid>/mem before linker init.
     * Path C (zygote hook): hook fork, inject into zygote child before
     *   returning to userspace.
     *
     * Primary plan: Path B (minimal kernel changes). Path A as fallback.
     * Implementation deferred - requires further validation.
     */
    (void)bprm;
}

static void __nocfi hook_bprm_committed(struct linux_binprm *bprm)
{
    orig_bprm_committed_t orig =
        (orig_bprm_committed_t)((u8 *)g_hook_bprm.trampoline + TRAMPOLINE_CODE_OFFSET);

    orig(bprm);

    /* 只对目标 UID 注入 */
    if (!uid_table_check())
        return;

    try_inject_preload(bprm);
}

/* ---------- 初始化 / 清理 ---------- */

int __nocfi prop_spoof_init(void)
{
    unsigned long addr;
    int ret;

    addr = sym_resolve("security_bprm_committed_creds");
    if (!addr) {
        pr_err("prop_spoof: security_bprm_committed_creds not found\n");
        return -ENOENT;
    }

    g_hook_bprm.target      = (void *)addr;
    g_hook_bprm.replacement = hook_bprm_committed;
    ret = hook_install(&g_hook_bprm);
    if (ret)
        pr_err("prop_spoof: hook install failed: %d\n", ret);

    return ret;
}

void prop_spoof_exit(void)
{
    if (g_hook_bprm.installed)
        hook_uninstall(&g_hook_bprm);
}
