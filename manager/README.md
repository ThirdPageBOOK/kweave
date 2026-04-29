# kweave Manager APK

这是给当前 `kweave` 内核模块配套的最小 Android manager 工程。

## 设计

- UI 进程只负责交互
- 真正的 trigger + ioctl 通过 `libsu` 的 root service 在同一个 root 进程里完成
- JNI 侧直接复用 [module/include/comm_protocol.h](F:\strange_env\module\include\comm_protocol.h) 里的协议常量

## 当前能力

- 连接内核通信通道
- 通过包名解析 UID
- 添加目标 UID
- 删除目标 UID
- 读取内核状态

## 目录

- [manager/app/src/main/java/io/kweave/manager/MainActivity.kt](F:\strange_env\manager\app\src\main\java\io\kweave\manager\MainActivity.kt)
- [manager/app/src/main/java/io/kweave/manager/service/KweaveRootService.kt](F:\strange_env\manager\app\src\main\java\io\kweave\manager\service\KweaveRootService.kt)
- [manager/app/src/main/cpp/kweavectl.cpp](F:\strange_env\manager\app\src\main\cpp\kweavectl.cpp)

## 后续建议

- 把 `GET_STATUS` 的 hook 数和 UID 数补成真实值
- 增加动态路径管理 UI
- 增加已安装应用列表与批量管理
- 加入连接状态、自检和错误码翻译
