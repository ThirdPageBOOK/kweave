// SPDX-License-Identifier: GPL-2.0

#include <linux/init.h>
#include <linux/list.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/spinlock.h>

#include "../include/sym_resolver.h"
#include "../include/uid_table.h"

/*
 * 外部接口声明（避免循环 include）
 */
extern int  fs_hooks_install(void);
extern void fs_hooks_uninstall(void);
extern int  proc_hooks_install(void);
extern void proc_hooks_uninstall(void);
extern void proc_hooks_set_self_module(struct module *m);
extern int  comm_init(void);
extern void comm_exit(void);
extern int  prop_spoof_init(void);
extern void prop_spoof_exit(void);

/*
 * 模块入口与自隐藏
 *
 * 自隐藏原理：从内核 modules 链表摘除自身，
 * 使 /proc/modules、/sys/module/ 和 lsmod 都看不到本模块。
 *
 * V4 验证结论：module_mutex 为 D 类型符号（已确认存在），
 * 需通过 kallsyms 获取其地址并持锁后执行 list_del，避免并发竞态。
 *
 * 需验证：THIS_MODULE->list 在 GKI 5.10 + 厂商补丁下是否仍为 list_head。
 */

typedef struct mutex *(*get_module_mutex_t)(void);

static void __nocfi module_hide(void)
{
    /*
     * 获取 module_mutex 地址并持锁
     * module_mutex 是 D 类型（数据符号），直接 sym_resolve 获取指针
     */
    struct mutex *mod_mutex =
        (struct mutex *)sym_resolve("module_mutex");

    if (mod_mutex)
        mutex_lock(mod_mutex);

    list_del_init(&THIS_MODULE->list);

    if (mod_mutex)
        mutex_unlock(mod_mutex);

    /*
     * 从 sysfs kobject 树摘除，消除 /sys/module/<name>
     * kobject_del 已确认为导出符号（T 类型）
     */
    kobject_del(&THIS_MODULE->mkobj.kobj);
}

static int __init mod_init(void)
{
    int ret;

    ret = sym_resolver_init();
    if (ret) {
        pr_err("mod_init: sym_resolver_init failed: %d\n", ret);
        return ret;
    }

    ret = uid_table_init();
    if (ret) {
        pr_err("mod_init: uid_table_init failed: %d\n", ret);
        return ret;
    }

    /*
     * 通知 proc_hooks 记录自身模块指针
     * 用于 m_show hook 中识别并跳过自身条目
     */
    proc_hooks_set_self_module(THIS_MODULE);

    ret = fs_hooks_install();
    if (ret) {
        pr_err("mod_init: fs_hooks_install failed: %d\n", ret);
        goto err_uid;
    }

    ret = proc_hooks_install();
    if (ret) {
        pr_err("mod_init: proc_hooks_install failed: %d\n", ret);
        goto err_fs;
    }

    ret = comm_init();
    if (ret) {
        pr_err("mod_init: comm_init failed: %d\n", ret);
        goto err_proc;
    }

    ret = prop_spoof_init();
    if (ret) {
        pr_warn("mod_init: prop_spoof_init failed: %d (non-fatal)\n", ret);
    }

    return 0;

err_proc:
    proc_hooks_uninstall();
err_fs:
    fs_hooks_uninstall();
err_uid:
    uid_table_destroy();
    return ret;
}

static void __exit mod_exit(void)
{
    prop_spoof_exit();
    comm_exit();
    proc_hooks_uninstall();
    fs_hooks_uninstall();
    uid_table_destroy();
}

module_init(mod_init);
module_exit(mod_exit);

MODULE_LICENSE("GPL");
/*
 * 需验证：MODULE_AUTHOR / MODULE_DESCRIPTION 字符串是否会被 ACE 扫描内核内存。
 * 如果会，应留空或填写无害的伪装字符串。
 */
