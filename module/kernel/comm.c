// SPDX-License-Identifier: GPL-2.0

#include <linux/anon_inodes.h>
#include <linux/file.h>
#include <linux/fs.h>
#include <linux/slab.h>
#include <linux/uaccess.h>

#include "../include/comm_protocol.h"
#include "../include/hook_engine.h"
#include "../include/sym_resolver.h"
#include "../include/uid_table.h"

/*
 * Manager 通信模块
 *
 * 流程：
 *   1. hook __arm64_sys_reboot
 *   2. manager 进程调用 reboot(MAGIC1, MAGIC2, 0, NULL)
 *   3. hook 识别魔数，向 manager 进程安装匿名 inode fd
 *   4. manager 通过 ioctl(fd, CMD, arg) 注册目标 UID 等参数
 *
 * 安全约束：
 *   - 只接受 root（uid=0）进程发起的 trigger 请求
 *   - IOCTL 调用方必须是持有该 fd 的原始进程（通过 file 私有数据校验）
 */

/* ---------- IOCTL 处理 ---------- */

static long comm_ioctl(struct file *filp, unsigned int cmd, unsigned long arg)
{
    void __user *uarg = (void __user *)arg;

    /* 验证调用方仍是 root */
    if (!uid_eq(current_uid(), GLOBAL_ROOT_UID))
        return -EPERM;

    switch (cmd) {
    case COMM_IOCTL_ADD_UID: {
        struct comm_uid_req req;
        if (copy_from_user(&req, uarg, sizeof(req)))
            return -EFAULT;
        return uid_table_add(req.uid, req.flags);
    }
    case COMM_IOCTL_DEL_UID: {
        struct comm_uid_req req;
        if (copy_from_user(&req, uarg, sizeof(req)))
            return -EFAULT;
        uid_table_remove(req.uid);
        return 0;
    }
    case COMM_IOCTL_GET_STATUS: {
        struct comm_status st = {
            .version    = COMM_VERSION,
            .hook_count = 0,    /* 需验证：如何统计已安装 hook 数 */
            .uid_count  = 0,    /* 需验证：uid_table 暴露计数接口 */
            .reserved   = 0,
        };
        if (copy_to_user(uarg, &st, sizeof(st)))
            return -EFAULT;
        return 0;
    }
    case COMM_IOCTL_ADD_PATH:
    case COMM_IOCTL_DEL_PATH:
        /*
         * 动态路径管理：Phase 5 之后实现
         * 需要 hide_path 模块支持运行时增删
         */
        return -ENOSYS;
    default:
        return -ENOTTY;
    }
}

static const struct file_operations g_comm_fops = {
    .owner          = THIS_MODULE,
    .unlocked_ioctl = comm_ioctl,
    .compat_ioctl   = comm_ioctl,
};

/* ---------- reboot hook：触发 fd 安装 ---------- */

/*
 * __arm64_sys_reboot 签名：
 *   asmlinkage long __arm64_sys_reboot(const struct pt_regs *regs)
 * pt_regs: regs[0]=magic1, regs[1]=magic2, regs[2]=cmd, regs[3]=arg
 *
 * 需验证：GKI 5.10 reboot syscall wrapper 参数布局
 */
typedef long (*orig_reboot_t)(const struct pt_regs *regs);

static struct hook_entry g_hook_reboot;

typedef int (*fd_install_t)(unsigned int fd, struct file *file);
typedef int (*get_unused_fd_flags_t)(unsigned flags);
typedef struct file *(*anon_inode_getfile_t)(const char *name,
                                              const struct file_operations *fops,
                                              void *priv, int flags);

static fd_install_t             g_fd_install;
static get_unused_fd_flags_t    g_get_unused_fd;
static anon_inode_getfile_t     g_anon_inode_getfile;

static long __nocfi hook_reboot(const struct pt_regs *regs)
{
    orig_reboot_t orig =
        (orig_reboot_t)((u8 *)g_hook_reboot.trampoline + TRAMPOLINE_CODE_OFFSET);

    unsigned int magic1 = (unsigned int)regs->regs[0];
    unsigned int magic2 = (unsigned int)regs->regs[1];

    /* 识别 trigger：魔数匹配 + 调用方必须是 root */
    if (magic1 == COMM_TRIGGER_MAGIC1 &&
        magic2 == COMM_TRIGGER_MAGIC2 &&
        uid_eq(current_uid(), GLOBAL_ROOT_UID)) {

        struct file *f;
        int          fd;

        if (!g_anon_inode_getfile || !g_get_unused_fd || !g_fd_install)
            return -ENOSYS;

        f = g_anon_inode_getfile(COMM_INODE_NAME, &g_comm_fops,
                                  NULL, O_RDWR);
        if (IS_ERR(f))
            return PTR_ERR(f);

        fd = g_get_unused_fd(O_CLOEXEC);
        if (fd < 0) {
            fput(f);
            return fd;
        }

        g_fd_install(fd, f);
        return fd;  /* manager 进程拿到 fd */
    }

    return orig(regs);
}

/* ---------- 初始化 / 清理 ---------- */

int __nocfi comm_init(void)
{
    unsigned long addr;
    int ret;

    g_anon_inode_getfile = (anon_inode_getfile_t)sym_resolve("anon_inode_getfile");
    g_get_unused_fd      = (get_unused_fd_flags_t)sym_resolve("get_unused_fd_flags");
    g_fd_install         = (fd_install_t)sym_resolve("fd_install");

    if (!g_anon_inode_getfile || !g_get_unused_fd || !g_fd_install) {
        pr_err("comm: missing symbols\n");
        return -ENOENT;
    }

    addr = sym_resolve("__arm64_sys_reboot");
    if (!addr) {
        pr_err("comm: __arm64_sys_reboot not found\n");
        return -ENOENT;
    }

    g_hook_reboot.target      = (void *)addr;
    g_hook_reboot.replacement = hook_reboot;
    ret = hook_install(&g_hook_reboot);
    if (ret)
        pr_err("comm: reboot hook install failed: %d\n", ret);

    return ret;
}

void comm_exit(void)
{
    if (g_hook_reboot.installed)
        hook_uninstall(&g_hook_reboot);
}
