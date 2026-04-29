# kweave 编译指南

## 第一次使用（只需执行一次）

### 1. 构建 Docker 镜像
```bash
docker build -t gki-builder F:/strange_env/module/
```

### 2. 克隆 GKI 5.10 内核头文件（约 2GB）
```bash
docker run --rm \
  -v F:/strange_env/kernel-headers:/build/kernel-headers \
  gki-builder clone-headers
```

---

## 每次编译模块

```bash
docker run --rm \
  -v F:/strange_env/kernel-headers:/build/kernel-headers \
  -v "F:/strange_env/module:/build/module" \
  gki-builder build
```

编译产物 `kweave.ko` 会出现在 `F:/strange_env/module/`。

---

## 推送到设备并测试

```bash
adb push F:/strange_env/module/kweave.ko //data/local/tmp/kweave.ko
adb shell su -c "insmod /data/local/tmp/kweave.ko"
adb shell su -c "dmesg | tail -30"
```

## 卸载模块

```bash
adb shell su -c "rmmod kweave"
```

---

## 换内核版本（如 6.1）

```bash
docker run --rm \
  -v F:/strange_env/kernel-headers-6.1:/build/kernel-headers \
  gki-builder clone-headers
# 需先修改 docker-entrypoint.sh 中的 branch 为 android14-6.1
```

---

## 验证模块单独编译

```bash
docker run --rm \
  -v F:/strange_env/kernel-headers:/build/kernel-headers \
  -v "F:/strange_env/module/tests/verify_phase1:/build/module" \
  gki-builder build
```
