// SPDX-License-Identifier: GPL-2.0

#include <linux/types.h>
#include <linux/dirent.h>
#include <linux/fs.h>
#include <linux/fdtable.h>
#include <linux/mm.h>
#include <linux/namei.h>
#include <linux/sched.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/uaccess.h>
#include <linux/uio.h>
#include <linux/vmalloc.h>

#include "../include/hook_engine.h"
#include "../include/hide_path.h"
#include "../include/sym_resolver.h"
#include "../include/uid_table.h"

/*
 * 文件系统 Hook 层
 *
 * Hook 目标：
 *   1. __arm64_sys_getdents64  — 目录列举，隐藏条目
 *   2. do_sys_openat2          — 文件打开，拦截黑名单路径
 *   3. do_faccessat            — 访问检查，否认路径存在
 *   4. vfs_statx               — stat 查询，否认路径存在
 *
 * BTI 处理：每个 hook 安装前检测目标函数头部指令，
 * 动态决定 patch 起始偏移（见 hook_engine.c）。
 *
 * 所有 hook 回调第一步：uid_table_check()，非目标 UID 立即调用原始函数。
 */

/* ---------- hook 描述符 ---------- */

static struct hook_entry g_hook_getdents64;
static struct hook_entry g_hook_openat2;
static struct hook_entry g_hook_faccessat;
static struct hook_entry g_hook_statx;

/* ---------- getdents64 hook ---------- */

/*
 * 原始函数签名（ARM64 syscall wrapper）：
 *   asmlinkage long __arm64_sys_getdents64(const struct pt_regs *regs)
 * pt_regs 中：regs->regs[0]=fd, regs->regs[1]=dirent, regs->regs[2]=count
 *
 * 需验证：GKI 5.10 的 getdents64 syscall wrapper 是否确实接收 pt_regs*
 */
typedef long (*orig_getdents64_t)(const struct pt_regs *regs);

struct linux_dirent64_kernel {
    u64            d_ino;
    s64            d_off;
    unsigned short d_reclen;
    unsigned char  d_type;
    char           d_name[];
};

static long __nocfi hook_getdents64(const struct pt_regs *regs)
{
    orig_getdents64_t orig = (orig_getdents64_t)((u8 *)g_hook_getdents64.trampoline + TRAMPOLINE_CODE_OFFSET);
    long ret;
    unsigned long dirent_user;
    char *buf, *ptr, *end;
    struct linux_dirent64_kernel *cur, *prev;
    unsigned long buf_size;

    /* 非目标 UID，直通 */
    if (!uid_table_check())
        return orig(regs);

    ret = orig(regs);
    if (ret <= 0)
        return ret;

    dirent_user = regs->regs[1];
    buf_size    = (unsigned long)ret;

    buf = vmalloc(buf_size);
    if (!buf)
        return ret;

    if (copy_from_user(buf, (void __user *)dirent_user, buf_size)) {
        vfree(buf);
        return ret;
    }

    prev = NULL;
    ptr  = buf;
    end  = buf + buf_size;

    while (ptr < end) {
        cur = (struct linux_dirent64_kernel *)ptr;

        if (cur->d_reclen == 0 || ptr + cur->d_reclen > end)
            break;

        if (hide_path_match_kernel(cur->d_name)) {
            /* 从结果中删除该条目：前移后续数据 */
            size_t remaining = end - (ptr + cur->d_reclen);
            memmove(ptr, ptr + cur->d_reclen, remaining);
            end -= cur->d_reclen;
            ret -= cur->d_reclen;
            /* prev 不更新，ptr 不推进 */
            continue;
        }

        prev = cur;
        ptr += cur->d_reclen;
    }

    if (copy_to_user((void __user *)dirent_user, buf, ret))
        ret = -EFAULT;

    vfree(buf);
    return ret;
}

/* ---------- openat2 hook ---------- */

/*
 * do_sys_openat2 签名（内核内部函数，非 syscall wrapper）：
 *   long do_sys_openat2(int dfd, const char __user *filename,
 *                       struct open_how *how)
 * 需验证：GKI 5.10 的 do_sys_openat2 签名是否与此一致
 */
typedef long (*orig_openat2_t)(int dfd,
                                const char __user *filename,
                                void *how);

static long __nocfi hook_openat2(int dfd,
                          const char __user *filename,
                          void *how)
{
    orig_openat2_t orig = (orig_openat2_t)((u8 *)g_hook_openat2.trampoline + TRAMPOLINE_CODE_OFFSET);

    if (!uid_table_check() || !filename || !access_ok(filename, 1))
        return orig(dfd, filename, how);

    if (hide_path_match(filename))
        return -ENOENT;

    return orig(dfd, filename, how);
}

/* ---------- faccessat hook ---------- */

/*
 * do_faccessat 签名：
 *   long do_faccessat(int dfd, const char __user *filename,
 *                     int mode, int flags)
 * 需验证：GKI 5.10 是否存在 do_faccessat（已确认符号存在，签名待验证）
 */
typedef long (*orig_faccessat_t)(int dfd,
                                  const char __user *filename,
                                  int mode, int flags);

static long __nocfi hook_faccessat(int dfd,
                             const char __user *filename,
                             int mode, int flags)
{
    orig_faccessat_t orig = (orig_faccessat_t)((u8 *)g_hook_faccessat.trampoline + TRAMPOLINE_CODE_OFFSET);

    if (!uid_table_check() || !filename || !access_ok(filename, 1))
        return orig(dfd, filename, mode, flags);

    if (hide_path_match(filename))
        return -ENOENT;

    return orig(dfd, filename, mode, flags);
}

/* ---------- vfs_statx hook ---------- */

/*
 * vfs_statx 签名：
 *   int vfs_statx(int dfd, const char __user *filename, int flags,
 *                 struct kstat *stat, u32 request_mask)
 * 需验证：GKI 5.10 的 vfs_statx 签名（参数顺序在不同版本有差异）
 */
typedef int (*orig_statx_t)(int dfd,
                             const char __user *filename,
                             int flags,
                             struct kstat *stat,
                             u32 request_mask);

static int __nocfi hook_statx(int dfd,
                       const char __user *filename,
                       int flags,
                       struct kstat *stat,
                       u32 request_mask)
{
    orig_statx_t orig = (orig_statx_t)((u8 *)g_hook_statx.trampoline + TRAMPOLINE_CODE_OFFSET);

    if (!uid_table_check() || !filename || !access_ok(filename, 1))
        return orig(dfd, filename, flags, stat, request_mask);

    if (hide_path_match(filename))
        return -ENOENT;

    return orig(dfd, filename, flags, stat, request_mask);
}

/* ---------- 安装 / 卸载 ---------- */

int __nocfi fs_hooks_install(void)
{
    unsigned long addr;
    int ret;

    addr = sym_resolve("__arm64_sys_getdents64");
    if (!addr) {
        pr_warn("fs_hooks: __arm64_sys_getdents64 not found, skip\n");
    } else {
        g_hook_getdents64.target      = (void *)addr;
        g_hook_getdents64.replacement = hook_getdents64;
        ret = hook_install(&g_hook_getdents64);
        if (ret)
            pr_warn("fs_hooks: getdents64 install failed: %d\n", ret);
        else
            pr_info("fs_hooks: getdents64 hook installed at %px\n", (void *)addr);
    }

    addr = sym_resolve("do_sys_openat2");
    if (!addr) {
        pr_warn("fs_hooks: do_sys_openat2 not found, skip\n");
    } else {
        g_hook_openat2.target      = (void *)addr;
        g_hook_openat2.replacement = hook_openat2;
        ret = hook_install(&g_hook_openat2);
        if (ret)
            pr_warn("fs_hooks: openat2 install failed: %d\n", ret);
        else
            pr_info("fs_hooks: openat2 hook installed at %px\n", (void *)addr);
    }

    addr = sym_resolve("do_faccessat");
    if (!addr) {
        pr_warn("fs_hooks: do_faccessat not found, skip\n");
    } else {
        g_hook_faccessat.target      = (void *)addr;
        g_hook_faccessat.replacement = hook_faccessat;
        ret = hook_install(&g_hook_faccessat);
        if (ret)
            pr_warn("fs_hooks: faccessat install failed: %d\n", ret);
        else
            pr_info("fs_hooks: faccessat hook installed at %px\n", (void *)addr);
    }

    addr = sym_resolve("vfs_statx");
    if (!addr) {
        pr_warn("fs_hooks: vfs_statx not found, skip\n");
    } else {
        g_hook_statx.target      = (void *)addr;
        g_hook_statx.replacement = hook_statx;
        ret = hook_install(&g_hook_statx);
        if (ret)
            pr_warn("fs_hooks: statx install failed: %d\n", ret);
        else
            pr_info("fs_hooks: statx hook installed at %px\n", (void *)addr);
    }

    return 0;
}

void fs_hooks_uninstall(void)
{
    if (g_hook_getdents64.installed)
        hook_uninstall(&g_hook_getdents64);
    if (g_hook_openat2.installed)
        hook_uninstall(&g_hook_openat2);
    if (g_hook_faccessat.installed)
        hook_uninstall(&g_hook_faccessat);
    if (g_hook_statx.installed)
        hook_uninstall(&g_hook_statx);
}
