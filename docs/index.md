# Fenestra

C++23 桌面应用框架：**内核 + 命令网关 + Web 前端**。写 C++ 命令、配 TOML、嵌 Web 页面，构建产物是单个可执行文件。

## 特性一览

- **单二进制交付**：前端资源内嵌，`fns build` 直接出可执行文件
- **命令网关**：`CommandDescriptor` 声明 C++ 命令，`fns gen bindings` 自动生成类型化前端绑定
- **声明式配置**：`Fenestra.toml` 配置窗口、安全、单实例、崩溃报告与运行时调优
- **插件进程隔离**：插件跑在独立进程宿主中，崩溃不带走主进程
- **诊断事件**：`navigation.intercepted` / `csp.violated` / `asset.miss` 推送到前端
- **三平台**：WebView2（Windows）、WKWebView（macOS）、WebKitGTK（Linux）

## 五分钟上手

```bash
git clone https://github.com/LinYuwei82/fenestra && cd fenestra
cmake -B build && cmake --build build

export FENESTRA_ROOT="$PWD"
./build/fns init hello
./build/fns dev --dir hello
```

详细步骤（含 Windows / macOS / Linux 各平台依赖）见 [上手教程](getting-started.md)。

## 文档导航

| 文档 | 内容 |
| ---- | ---- |
| [上手教程](getting-started.md) | 从零构建第一个窗口应用，含热更新与生产构建 |
| [API 参考](api.md) | C++ 命令注解、前端绑定、诊断事件与 TOML 字段 |
| [插件宿主](plugin-host.md) | 插件独立进程宿主的设计与协议 |
| [迁移指南](migration.md) | 跨版本升级与破坏性变更说明 |

## 参与贡献

构建、测试与提交规范见仓库根目录的 [CONTRIBUTING.md](https://github.com/LinYuwei82/fenestra/blob/main/CONTRIBUTING.md)。
