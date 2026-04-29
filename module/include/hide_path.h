#pragma once

#include <linux/types.h>

/*
 * 需要隐藏的路径黑名单
 * 对目标 UID 的进程，以下路径返回 ENOENT
 */

/* 黑名单条目 */
struct hide_path {
    const char *path;
    size_t      len;
};

/* 对外接口 */
int  hide_path_match(const char __user *upath);
int  hide_path_match_kernel(const char *kpath);
