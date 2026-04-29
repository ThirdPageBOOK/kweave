// SPDX-License-Identifier: GPL-2.0

#include <linux/dcache.h>
#include <linux/fs.h>
#include <linux/namei.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/uaccess.h>

#include "../include/hide_path.h"

/*
 * 路径黑名单
 * 规则：完整路径前缀匹配，或文件名精确匹配
 *
 * 隐蔽性要求：不含 "root"、"magisk"、"ksu"、"apatch" 等关键词的注释或字符串
 * 此处字符串仅在内核内存中存在，不出现在模块 ELF 的可见 section——
 * 但 ACE 若做内核内存扫描仍可能发现，需评估是否加密存储。
 * 需验证：ACE 是否扫描内核模块的 rodata section
 */
static const char * const g_hidden_paths[] = {
    /* su 二进制 */
    "/su",
    "/sbin/su",
    "/system/bin/su",
    "/system/xbin/su",
    "/system/sbin/su",
    "/system/usr/we-need-root/su",
    "/vendor/bin/su",

    /* 数据目录（使用中性路径描述）*/
    "/data/adb",
    "/sbin/.core",
    "/sbin/.magisk",

    /* 常见 root 工具二进制 */
    "/system/bin/busybox",
    "/system/xbin/busybox",
    "/system/xbin/daemonsu",
    "/system/xbin/sugote",

    /* prop 文件（避免读取到真实值）*/
    "/system/addon.d/99-magisk.sh",
    "/cache/.disable_magisk",
};

#define HIDDEN_PATHS_COUNT \
    (sizeof(g_hidden_paths) / sizeof(g_hidden_paths[0]))

/*
 * 从用户空间路径检查是否需要隐藏
 * 返回 1 需隐藏，0 不需要
 */
int hide_path_match(const char __user *upath)
{
    char *kpath;
    int   ret;

    if (!upath)
        return 0;

    kpath = strndup_user(upath, PATH_MAX);
    if (IS_ERR(kpath))
        return 0;

    ret = hide_path_match_kernel(kpath);
    kfree(kpath);
    return ret;
}

int hide_path_match_kernel(const char *kpath)
{
    size_t i, plen, klen;

    if (!kpath)
        return 0;

    klen = strlen(kpath);

    for (i = 0; i < HIDDEN_PATHS_COUNT; i++) {
        plen = strlen(g_hidden_paths[i]);

        /* 前缀匹配：kpath 以 g_hidden_paths[i] 开头 */
        if (klen >= plen &&
            memcmp(kpath, g_hidden_paths[i], plen) == 0) {
            /* 确保是路径边界，不误匹配 /data/adb_backup 等 */
            if (klen == plen ||
                kpath[plen] == '/' ||
                kpath[plen] == '\0')
                return 1;
        }
    }
    return 0;
}
