#!/bin/bash
set -e

KERNEL_SRC=/build/kernel-headers
MODULE_SRC=/build/module

# 检查内核头文件是否存在
if [ ! -d "$KERNEL_SRC" ]; then
    echo "[ERROR] 内核头文件不存在: $KERNEL_SRC"
    echo "请先运行: docker run ... clone-headers"
    exit 1
fi

# 如果传入 clone-headers 命令，从清华镜像克隆内核源码
if [ "$1" = "clone-headers" ]; then
    echo "[*] 从清华镜像克隆 GKI android12-5.10 内核源码..."
    git clone \
        https://mirrors.tuna.tsinghua.edu.cn/git/AOSP/kernel/common.git \
        --branch android12-5.10 \
        --depth 1 \
        "$KERNEL_SRC"

    echo "[*] 生成内核配置..."
    cd "$KERNEL_SRC"
    make ARCH=arm64 gki_defconfig

    echo "[*] 准备头文件（scripts/mod 等）..."
    make ARCH=arm64 \
         CC=clang \
         LLVM=1 \
         LLVM_IAS=1 \
         CROSS_COMPILE=aarch64-linux-gnu- \
         scripts prepare modules_prepare -j$(nproc)

    echo "[✓] 内核头文件准备完成"
    exit 0
fi

# 如果传入 build 命令，编译模块
if [ "$1" = "build" ]; then
    echo "[*] 编译内核模块..."
    make -C "$KERNEL_SRC" \
         M="$MODULE_SRC" \
         ARCH=arm64 \
         CC=clang \
         LLVM=1 \
         LLVM_IAS=1 \
         CROSS_COMPILE=aarch64-linux-gnu- \
         -j$(nproc) modules
    echo "[✓] 编译完成，.ko 文件在 $MODULE_SRC/"
    exit 0
fi

# 默认进入 bash
exec "$@"
