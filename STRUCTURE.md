# 目录结构说明

```
kweave/
├── README.md                    # 项目简介
├── STRUCTURE.md                 # 本文件
│
├── module/                      # 内核模块源码及编译环境
│   ├── Makefile                 # 模块编译规则
│   ├── Dockerfile               # 编译用 Docker 镜像定义
│   ├── docker-entrypoint.sh     # 镜像入口：支持 clone-headers / build 命令
│   ├── BUILD.md                 # 编译、推送、调试操作手册
│   │
│   ├── include/                 # 模块内部头文件
│   │   ├── hook_engine.h        # hook 引擎接口（install/uninstall）
│   │   ├── sym_resolver.h       # 符号解析接口
│   │   ├── comm_protocol.h      # userspace 通信协议定义
│   │   ├── hide_path.h          # 隐藏路径列表接口
│   │   └── uid_table.h          # UID 白名单接口
│   │
│   ├── kernel/                  # C 源文件
│   │   ├── main.c               # 模块入口/出口，模块自隐藏
│   │   ├── hook_engine.c        # ARM64 inline hook 引擎（trampoline 分配、patch/unpatch）
│   │   ├── sym_resolver.c       # kallsyms 符号解析封装
│   │   ├── fs_hooks.c           # 文件系统 hook（getdents64/openat2/faccessat/statx）
│   │   ├── proc_hooks.c         # /proc hook（m_show/vfs_read）
│   │   ├── prop_spoof.c         # 属性伪造 hook（bprm_committed_creds）
│   │   ├── comm.c               # userspace 通信（reboot syscall 复用）
│   │   ├── hide_path.c          # 隐藏路径/文件名列表管理
│   │   └── uid_table.c          # UID 白名单增删查
│   │
│   ├── tests/
│   │   └── verify_phase1/       # 独立验证模块（编译环境 smoke test）
│   │       ├── Makefile
│   │       └── verify_phase1.c
│   │
│   └── userspace/               # 预留：userspace 控制工具（待开发）
│
├── kernel-headers/              # GKI android12-5.10 内核头文件（docker clone-headers 生成）
│
├── docs/                        # 设计与开发文档
│   ├── project_overview.md      # 项目总览：架构、hook 设计、已解决/未解决问题
│   ├── arch_design.md           # 反检测架构设计（目标与方案）
│   ├── dev_constraints.md       # 开发约束与风险清单（编码前必读）
│   ├── reference_architecture.md # 参考：KernelSU/APatch/SukiSU 架构对比
│   ├── learning_guide.md        # 代码原理学习指南（面向从零理解）
│   ├── kweave_study_guide.md    # 自学复现路线图（消化项目、独立重写）
│   └── logs/
│       ├── test_log.md          # 集成测试记录
│       └── last_kmsg.txt        # 设备 crash 日志（调试用）
│
└── reference/                   # 第三方参考资料（只读）
    ├── APatch/                  # APatch 源码（参考 supercall/KPM 接口）
    ├── KernelSU/                # KernelSU 源码
    ├── SukiSU-Ultra/            # SukiSU-Ultra 源码
    ├── APatch-11142.zip
    ├── KernelSU-3.2.4.zip
    └── SukiSU-Ultra-4.1.2.zip
```

## 关键路径速查

| 目的 | 路径 |
|------|------|
| 编译模块 | `module/BUILD.md` |
| Hook 引擎实现 | `module/kernel/hook_engine.c` |
| 开发约束（必读） | `docs/dev_constraints.md` |
| 当前未解决 bug | `docs/project_overview.md` § 五 |
| 自学复现路线 | `docs/kweave_study_guide.md` |
