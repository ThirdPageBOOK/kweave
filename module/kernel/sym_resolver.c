// SPDX-License-Identifier: GPL-2.0

#include <linux/kernel.h>
#include <linux/kprobes.h>
#include <linux/module.h>

#include "../include/sym_resolver.h"

/*
 * 通过 kprobe 获取 kallsyms_lookup_name 的真实地址
 *
 * 原理：kprobe 注册时内核会解析符号并填写 kp.addr，
 * 在 kptr_restrict=2 的情况下这是获取内核函数地址的可靠方法。
 * 已确认：CONFIG_KPROBES=y，kallsyms_lookup_name 符号存在。
 */

static kallsyms_lookup_name_t g_lookup_fn = NULL;

static int resolver_kprobe_pre(struct kprobe *p, struct pt_regs *regs)
{
    return 0;
}

int sym_resolver_init(void)
{
    struct kprobe kp = {
        .symbol_name = "kallsyms_lookup_name",
        .pre_handler = resolver_kprobe_pre,
    };
    int ret;

    if (g_lookup_fn)
        return 0;

    ret = register_kprobe(&kp);
    if (ret < 0) {
        pr_err("sym_resolver: kprobe register failed: %d\n", ret);
        return ret;
    }

    g_lookup_fn = (kallsyms_lookup_name_t)kp.addr;
    unregister_kprobe(&kp);

    if (!g_lookup_fn) {
        pr_err("sym_resolver: got null addr\n");
        return -EFAULT;
    }

    return 0;
}

unsigned long __nocfi sym_resolve(const char *name)
{
    unsigned long addr;

    if (!g_lookup_fn) {
        pr_warn("sym_resolver: not initialized\n");
        return 0;
    }

    addr = g_lookup_fn(name);

    /*
     * 需验证：GKI 5.10 + kptr_restrict=2 下，内核模块内部调用
     * kallsyms_lookup_name 是否能拿到真实地址（非零）。
     * 如果仍返回 0，需要改用 kprobe 逐符号解析的备用路径。
     */
    if (!addr)
        pr_warn("sym_resolver: '%s' not found\n", name);

    return addr;
}

int __nocfi sym_resolve_batch(const char **name_arr, unsigned long *addr_arr, int count)
{
    int i, failed = 0;

    for (i = 0; i < count; i++) {
        addr_arr[i] = sym_resolve(name_arr[i]);
        if (!addr_arr[i])
            failed++;
    }

    return failed;
}
