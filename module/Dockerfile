FROM ubuntu:22.04

ENV DEBIAN_FRONTEND=noninteractive

# 基础编译工具
RUN apt-get update && apt-get install -y \
    bc \
    bison \
    build-essential \
    cpio \
    curl \
    flex \
    git \
    kmod \
    libelf-dev \
    libssl-dev \
    lz4 \
    pahole \
    python3 \
    python3-pip \
    rsync \
    unzip \
    wget \
    zip \
    # ARM64 交叉编译工具链
    gcc-aarch64-linux-gnu \
    binutils-aarch64-linux-gnu \
    # LLVM/Clang（GKI 需要 clang 编译）
    clang \
    llvm \
    lld \
    && rm -rf /var/lib/apt/lists/*

# aarch64 交叉编译环境变量
ENV ARCH=arm64
ENV CROSS_COMPILE=aarch64-linux-gnu-
ENV CC=clang
ENV LLVM=1
ENV LLVM_IAS=1

WORKDIR /build

# 入口脚本
COPY docker-entrypoint.sh /usr/local/bin/
RUN chmod +x /usr/local/bin/docker-entrypoint.sh

ENTRYPOINT ["/usr/local/bin/docker-entrypoint.sh"]
CMD ["/bin/bash"]
