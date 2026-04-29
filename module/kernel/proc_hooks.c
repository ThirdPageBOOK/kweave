// SPDX-License-Identifier: GPL-2.0

#include <linux/fs.h>
#include <linux/mm.h>
#include <linux/module.h>
#include <linux/proc_fs.h>
#include <linux/seq_file.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/uaccess.h>
#include <linux/vmalloc.h>

#include "../include/hook_engine.h"
#include "../include/sym_resolver.h"
#include "../include/uid_table.h"

/*
 * /proc 过滤层
 *
 * 过滤目标（对目标 UID）：
 *   1. /proc/modules      — m_show hook，移除自身模块条目
 *   2. /proc/cmdline      — vfs_read hook，清除 BL 解锁相关参数
 *   3. /proc/self/status  — vfs_read hook，将 TracerPid 清零
 *   4. /proc/self/maps    — vfs_read hook，移除 hook 内存映射行
 *
 * 方案选择：
 *   - /proc/modules 使用 m_show hook（seq_file 层），精确过滤单条目
 *   - 其余使用 vfs_read hook，在返回数据中做字符串替换
 *
 * 需验证：m_show 有两个版本（m_show 和 m_show.15654），
 * 需确认 /proc/modules 实际挂载的是哪个。
 * 临时策略：两个都 hook。
 */

/* ---------- m_show hook（/proc/modules 条目过滤）---------- */

/*
 * m_show 签名：
 *   static int m_show(struct seq_file *m, void *p)
 * p 指向 struct module *
 *
 * 需验证：GKI 5.10 的 m_show 函数签名是否一致
 */
typedef int (*orig_m_show_t)(struct seq_file *m, void *p);

static struct hook_entry g_hook_m_show;
static struct hook_entry g_hook_m_show2; /* m_show.15654 备用 */

/*
 * 我们自己模块的地址范围，用于在 m_show 中识别并跳过自身。
 * 在 mod_init 中填充。
 * 需验证：THIS_MODULE 指针在 m_show 的 p 参数中是否可直接比较。
 */
static struct module *g_self_module = NULL;

static int __nocfi hook_m_show(struct seq_file *m, void *p)
{
    orig_m_show_t orig = (orig_m_show_t)((u8 *)g_hook_m_show.trampoline + TRAMPOLINE_CODE_OFFSET);
    struct module *mod = (struct module *)p;

    /*
     * 跳过自身模块条目
     * 非目标 UID 也需要跳过（自隐藏对所有进程生效）
     */
    if (g_self_module && mod == g_self_module)
        return 0;

    return orig(m, p);
}

static int __nocfi hook_m_show2(struct seq_file *m, void *p)
{
    orig_m_show_t orig = (orig_m_show_t)((u8 *)g_hook_m_show2.trampoline + TRAMPOLINE_CODE_OFFSET);
    struct module *mod = (struct module *)p;

    if (g_self_module && mod == g_self_module)
        return 0;

    return orig(m, p);
}

/* ---------- vfs_read hook（/proc 文件内容过滤）---------- */

typedef ssize_t (*orig_vfs_read_t)(struct file *file, char __user *buf,
                                    size_t count, loff_t *pos);

static struct hook_entry g_hook_vfs_read;

/* Per-CPU recursion guard: prevents re-entrant hook calls */
static DEFINE_PER_CPU(int, g_vfs_read_depth);

/*
 * 需要过滤的 /proc 文件路径名（文件名部分）
 * 通过 file->f_path.dentry->d_name.name 匹配
 */
#define PROC_CMDLINE  "cmdline"
#define PROC_STATUS   "status"
#define PROC_MAPS     "maps"

/* cmdline 中需要清除的参数关键词 */
static const char * const g_cmdline_strip[] = {
    "androidboot.verifiedbootstate=orange",
    "androidboot.flash.locked=0",
    "androidboot.selinux=permissive",
};
#define CMDLINE_STRIP_COUNT \
    (sizeof(g_cmdline_strip) / sizeof(g_cmdline_strip[0]))

/*
 * 在 buf 中将 keyword 替换为等长空格（保持偏移不变）
 * 返回替换次数
 */
static int strip_keyword(char *buf, size_t len, const char *keyword)
{
    size_t klen = strlen(keyword);
    char  *p    = buf;
    int    count = 0;

    while (p + klen <= buf + len) {
        p = memchr(p, keyword[0], buf + len - p);
        if (!p)
            break;
        if (memcmp(p, keyword, klen) == 0) {
            memset(p, ' ', klen);
            count++;
            p += klen;
        } else {
            p++;
        }
    }
    return count;
}

/*
 * 将 "TracerPid:\t<N>\n" 中的 N 替换为 0
 * 保持行长度不变（最多 9 位数字 -> 补空格）
 * 需验证：Android 15 的 /proc/self/status 中 TracerPid 行格式
 */
static void zero_tracer_pid(char *buf, size_t len)
{
    const char key[] = "TracerPid:";
    char *p = buf;
    char *found;

    while (p + sizeof(key) < buf + len) {
        found = strnstr(p, key, buf + len - p);
        if (!found)
            break;
        p = found + sizeof(key) - 1;
        /* 跳过 tab/空格 */
        while (p < buf + len && (*p == '\t' || *p == ' '))
            p++;
        /* 将数字替换为 0，其余补空格 */
        if (p < buf + len && *p >= '0' && *p <= '9') {
            char *end2 = p;
            size_t num_len;
            while (end2 < buf + len && *end2 >= '0' && *end2 <= '9')
                end2++;
            num_len = end2 - p;
            *p = '0';
            if (num_len > 1)
                memset(p + 1, ' ', num_len - 1);
        }
        break;
    }
}

/*
 * maps 过滤：移除包含 "[anon:" 的行（trampoline 内存特征）
 * 需验证：vmalloc 分配的 trampoline 在 maps 中的具体显示格式
 */
static ssize_t filter_maps(char *buf, ssize_t len)
{
    char *p   = buf;
    char *end = buf + len;

    while (p < end) {
        char *nl = memchr(p, '\n', end - p);
        if (!nl)
            break;
        nl++; /* 包含换行符 */

        /*
         * 需验证：trampoline 的 vmalloc 内存在 maps 中的标识
         * 暂时只过滤明显的 [anon:hook] 标记
         */
        if (strnstr(p, "[anon:hook]", nl - p)) {
            memmove(p, nl, end - nl);
            end  -= (nl - p);
            len  -= (nl - p);
            continue;
        }
        p = nl;
    }
    return len;
}

static ssize_t __nocfi hook_vfs_read(struct file *file, char __user *ubuf,
                              size_t count, loff_t *pos)
{
    orig_vfs_read_t orig = (orig_vfs_read_t)((u8 *)g_hook_vfs_read.trampoline + TRAMPOLINE_CODE_OFFSET);
    const char *fname;
    ssize_t ret;
    char   *kbuf;
    bool    is_cmdline, is_status, is_maps;

    /* Recursion guard: vmalloc/copy_to_user inside the hook can re-enter vfs_read */
    if (__this_cpu_read(g_vfs_read_depth))
        return orig(file, ubuf, count, pos);

    /* 仅对目标 UID 过滤 */
    if (!uid_table_check())
        return orig(file, ubuf, count, pos);

    /* 只处理 /proc 下的特定文件 */
    if (!file || !file->f_path.dentry)
        return orig(file, ubuf, count, pos);

    fname = file->f_path.dentry->d_name.name;
    is_cmdline = (strcmp(fname, PROC_CMDLINE) == 0);
    is_status  = (strcmp(fname, PROC_STATUS)  == 0);
    is_maps    = (strcmp(fname, PROC_MAPS)    == 0);

    if (!is_cmdline && !is_status && !is_maps)
        return orig(file, ubuf, count, pos);

    ret = orig(file, ubuf, count, pos);
    if (ret <= 0)
        return ret;

    /* Skip kernel-internal calls where ubuf is a kernel address */
    if (!access_ok(ubuf, ret))
        return ret;

    __this_cpu_inc(g_vfs_read_depth);

    kbuf = vmalloc(ret);
    if (!kbuf) {
        __this_cpu_dec(g_vfs_read_depth);
        return ret;
    }

    if (copy_from_user(kbuf, ubuf, ret)) {
        vfree(kbuf);
        __this_cpu_dec(g_vfs_read_depth);
        return ret;
    }

    if (is_cmdline) {
        size_t i;
        for (i = 0; i < CMDLINE_STRIP_COUNT; i++)
            strip_keyword(kbuf, ret, g_cmdline_strip[i]);
    }

    if (is_status)
        zero_tracer_pid(kbuf, ret);

    if (is_maps)
        ret = filter_maps(kbuf, ret);

    if (copy_to_user(ubuf, kbuf, ret))
        ret = -EFAULT;

    vfree(kbuf);
    __this_cpu_dec(g_vfs_read_depth);
    return ret;
}

/* ---------- 安装 / 卸载 ---------- */

void proc_hooks_set_self_module(struct module *m)
{
    g_self_module = m;
}

int __nocfi proc_hooks_install(void)
{
    unsigned long addr;
    int ret;

    /* m_show — 主版本 */
    addr = sym_resolve("m_show");
    if (!addr) {
        pr_warn("proc_hooks: m_show not found\n");
    } else {
        g_hook_m_show.target      = (void *)addr;
        g_hook_m_show.replacement = hook_m_show;
        ret = hook_install(&g_hook_m_show);
        if (ret)
            pr_warn("proc_hooks: m_show install failed: %d\n", ret);
    }

    /*
     * m_show.15654 — 备用版本
     * 需验证：是否确实存在第二个版本，以及是否都被 /proc/modules 使用
     */
    addr = sym_resolve("m_show.15654");
    if (addr) {
        g_hook_m_show2.target      = (void *)addr;
        g_hook_m_show2.replacement = hook_m_show2;
        ret = hook_install(&g_hook_m_show2);
        if (ret)
            pr_warn("proc_hooks: m_show.15654 install failed: %d\n", ret);
    }

    /* vfs_read — temporarily disabled for stability testing */
    (void)hook_vfs_read;
    (void)g_hook_vfs_read;
    (void)g_vfs_read_depth;
#if 0
    addr = sym_resolve("vfs_read");
    if (!addr) {
        pr_err("proc_hooks: vfs_read not found\n");
        return -ENOENT;
    }
    g_hook_vfs_read.target      = (void *)addr;
    g_hook_vfs_read.replacement = hook_vfs_read;
    ret = hook_install(&g_hook_vfs_read);
    if (ret) {
        pr_err("proc_hooks: vfs_read install failed: %d\n", ret);
        return ret;
    }
#endif

    return 0;
}

void proc_hooks_uninstall(void)
{
    if (g_hook_m_show.installed)
        hook_uninstall(&g_hook_m_show);
    if (g_hook_m_show2.installed)
        hook_uninstall(&g_hook_m_show2);
    if (g_hook_vfs_read.installed)
        hook_uninstall(&g_hook_vfs_read);
}
