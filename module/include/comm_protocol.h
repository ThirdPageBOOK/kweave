#pragma once

/*
 * Manager <-> 内核通信接口定义
 *
 * 隐蔽性设计原则：
 *   - 不使用具名 /dev/ 节点，改用匿名 inode
 *   - 魔数和命令码选用看起来像正常内核值的数字
 *   - 通过 reboot syscall 特定参数触发 fd 安装（参考 KernelSU，但魔数完全不同）
 *   - IOCTL 魔数选用不与已知驱动冲突的字符
 *
 * 触发方式：
 *   manager 进程调用 syscall(__NR_reboot, TRIGGER_MAGIC1, TRIGGER_MAGIC2, 0, NULL)
 *   内核 reboot hook 识别魔数后，向该进程安装匿名 inode fd
 *   后续通过该 fd 的 ioctl 进行通信
 */

/* reboot syscall 触发魔数（看起来像合法的 reboot 参数变体）*/
#define COMM_TRIGGER_MAGIC1   0x4C4F4F50U   /* "LOOP" — 无语义，非标准 reboot magic */
#define COMM_TRIGGER_MAGIC2   0x53544F50U   /* "STOP" */

/* 匿名 inode 名（使用内核常见格式，不含项目关键词）*/
#define COMM_INODE_NAME       "[pipe:internal]"

/* IOCTL 魔数：选用不常见的 ASCII 字符 */
#define COMM_IOCTL_MAGIC      0x5C

/* IOCTL 命令 */
#define COMM_IOCTL_ADD_UID    _IOW(COMM_IOCTL_MAGIC, 1, struct comm_uid_req)
#define COMM_IOCTL_DEL_UID    _IOW(COMM_IOCTL_MAGIC, 2, struct comm_uid_req)
#define COMM_IOCTL_GET_STATUS _IOR(COMM_IOCTL_MAGIC, 3, struct comm_status)
#define COMM_IOCTL_ADD_PATH   _IOW(COMM_IOCTL_MAGIC, 4, struct comm_path_req)
#define COMM_IOCTL_DEL_PATH   _IOW(COMM_IOCTL_MAGIC, 5, struct comm_path_req)

/* UID 注册请求 */
struct comm_uid_req {
    __u32 uid;
    __u32 flags;    /* HIDE_FLAG_* 组合 */
};

/* 状态查询响应 */
struct comm_status {
    __u32 version;
    __u32 hook_count;       /* 已安装 hook 数量 */
    __u32 uid_count;        /* 已注册目标 UID 数量 */
    __u32 reserved;
};

/* 动态路径管理请求 */
struct comm_path_req {
    char path[256];
};

/* 协议版本 */
#define COMM_VERSION  0x0001U
