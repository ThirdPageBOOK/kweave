// SPDX-License-Identifier: GPL-2.0

#include <linux/cred.h>
#include <linux/hashtable.h>
#include <linux/rcupdate.h>
#include <linux/sched.h>
#include <linux/slab.h>
#include <linux/spinlock.h>
#include <linux/uidgid.h>

#include "../include/uid_table.h"

/*
 * per-UID 过滤表，使用内核 hashtable + RCU 实现
 * 读多写少场景，RCU 保证 hook 热路径上零锁开销
 */

#define UID_HASH_BITS 8  /* 256 桶，足够游戏包数量 */

struct uid_entry {
    uid_t            uid;
    u32              flags;
    struct hlist_node node;
    struct rcu_head  rcu;
};

static DEFINE_HASHTABLE(g_uid_table, UID_HASH_BITS);
static DEFINE_SPINLOCK(g_uid_lock);

int uid_table_init(void)
{
    hash_init(g_uid_table);
    return 0;
}

void uid_table_destroy(void)
{
    struct uid_entry *e;
    struct hlist_node *tmp;
    unsigned int bkt;

    spin_lock(&g_uid_lock);
    hash_for_each_safe(g_uid_table, bkt, tmp, e, node) {
        hash_del_rcu(&e->node);
        kfree_rcu(e, rcu);
    }
    spin_unlock(&g_uid_lock);

    synchronize_rcu();
}

int uid_table_add(uid_t uid, u32 flags)
{
    struct uid_entry *e;

    /* 已存在则更新 flags */
    spin_lock(&g_uid_lock);
    hash_for_each_possible(g_uid_table, e, node, uid) {
        if (e->uid == uid) {
            e->flags = flags;
            spin_unlock(&g_uid_lock);
            return 0;
        }
    }
    spin_unlock(&g_uid_lock);

    e = kzalloc(sizeof(*e), GFP_KERNEL);
    if (!e)
        return -ENOMEM;

    e->uid   = uid;
    e->flags = flags;

    spin_lock(&g_uid_lock);
    hash_add_rcu(g_uid_table, &e->node, uid);
    spin_unlock(&g_uid_lock);

    return 0;
}

void uid_table_remove(uid_t uid)
{
    struct uid_entry *e;

    spin_lock(&g_uid_lock);
    hash_for_each_possible(g_uid_table, e, node, uid) {
        if (e->uid == uid) {
            hash_del_rcu(&e->node);
            kfree_rcu(e, rcu);
            break;
        }
    }
    spin_unlock(&g_uid_lock);
}

u32 uid_table_check_uid(uid_t uid)
{
    struct uid_entry *e;
    u32 flags = 0;

    rcu_read_lock();
    hash_for_each_possible_rcu(g_uid_table, e, node, uid) {
        if (e->uid == uid) {
            flags = e->flags;
            break;
        }
    }
    rcu_read_unlock();

    return flags;
}

/* hook 热路径调用，RCU 读，无锁 */
u32 uid_table_check(void)
{
    return uid_table_check_uid(
        from_kuid_munged(&init_user_ns, current_uid()));
}
