#pragma once

#include <linux/types.h>

/*
 * per-UID 过滤表
 * 决定某个 UID 是否需要进入隐藏模式
 */

#define HIDE_FLAG_FS        BIT(0)  /* 隐藏文件系统特征 */
#define HIDE_FLAG_PROC      BIT(1)  /* 过滤 /proc 输出 */
#define HIDE_FLAG_PROPS     BIT(2)  /* 伪造系统属性 */
#define HIDE_FLAG_MODULES   BIT(3)  /* 隐藏内核模块 */
#define HIDE_FLAG_ALL       (HIDE_FLAG_FS | HIDE_FLAG_PROC | \
                             HIDE_FLAG_PROPS | HIDE_FLAG_MODULES)

int  uid_table_init(void);
void uid_table_destroy(void);

/* 注册目标 UID，flags 为 HIDE_FLAG_* 组合 */
int  uid_table_add(uid_t uid, u32 flags);
void uid_table_remove(uid_t uid);

/* 查询当前进程是否为目标，返回 flags 或 0 */
u32  uid_table_check(void);

/* 查询指定 UID */
u32  uid_table_check_uid(uid_t uid);
