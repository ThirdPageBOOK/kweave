// SPDX-License-Identifier: GPL-2.0
/* verify_phase1 v7: BTI scan via get_kernel_nofault */
#include <linux/init.h>
#include <linux/kprobes.h>
#include <linux/module.h>

typedef unsigned long (*ksym_fn_t)(const char *);

static int kp_pre(struct kprobe *p, struct pt_regs *regs) { return 0; }

#define INSN_BTI_C  0xD503245FU
#define INSN_BTI_J  0xD503249FU
#define INSN_BTI_JC 0xD50324DFU
#define INSN_NOP    0xD503201FU

static const char *classify(u32 insn)
{
    if (insn == INSN_BTI_C || insn == INSN_BTI_J || insn == INSN_BTI_JC)
        return "BTI";
    if (insn == INSN_NOP)
        return "NOP";
    return "normal";
}

static int __init verify_init(void)
{
    struct kprobe kp;
    ksym_fn_t fn;
    int ret;
    int i;

    static const char * const syms[] = {
        "vfs_read",
        "commit_creds",
        "__arm64_sys_getdents64",
        "do_sys_openat2",
        "do_faccessat",
        "vfs_statx",
        "security_file_open",
        "m_show",
        "security_bprm_committed_creds",
        "__arm64_sys_reboot",
        NULL
    };

    pr_info("=== verify_phase1 v7 ===\n");

    memset(&kp, 0, sizeof(kp));
    kp.symbol_name = "kallsyms_lookup_name";
    kp.pre_handler = kp_pre;
    ret = register_kprobe(&kp);
    if (ret) { pr_err("[V7] kprobe fail %d\n", ret); return -EAGAIN; }
    fn = (ksym_fn_t)kp.addr;
    unregister_kprobe(&kp);
    if (!fn) { pr_err("[V7] fn=NULL\n"); return -EAGAIN; }

    pr_info("[V7] BTI scan:\n");
    for (i = 0; syms[i]; i++) {
        unsigned long addr = fn(syms[i]);
        u32 insn = 0;
        if (!addr) {
            pr_info("[V7] %-40s addr=0\n", syms[i]);
            continue;
        }
        ret = get_kernel_nofault(insn, (u32 *)addr);
        if (ret)
            pr_info("[V7] %-40s addr=%px read_err=%d\n", syms[i], (void *)addr, ret);
        else
            pr_info("[V7] %-40s addr=%px insn=0x%08x %s\n",
                    syms[i], (void *)addr, insn, classify(insn));
    }
    pr_info("[V7] DONE\n");
    return -EAGAIN;
}

static void __exit verify_exit(void) {}
module_init(verify_init);
module_exit(verify_exit);
MODULE_LICENSE("GPL");
