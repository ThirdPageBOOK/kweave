#pragma once

#include <linux/types.h>

/*
 * 运行时内核符号解析器
 * 约束：kptr_restrict=2，所有地址必须运行时解析，禁止硬编码
 * 约束：kallsyms_lookup_name 已确认存在于本设备 (5.10.236 GKI)
 */

typedef unsigned long (*kallsyms_lookup_name_t)(const char *name);

/* 初始化符号解析器，必须在任何 hook 操作前调用 */
int sym_resolver_init(void);

/* 解析内核符号地址，失败返回 0 */
unsigned long sym_resolve(const char *name);

/* 批量解析，name_arr 以 NULL 结尾，addr_arr 存储结果 */
int sym_resolve_batch(const char **name_arr, unsigned long *addr_arr, int count);
