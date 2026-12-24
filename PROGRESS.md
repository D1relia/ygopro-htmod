# 开发进度交接（PROGRESS）

更新时间：2026-12-24 13:38

## 本次已完成
- **完成独立客户端 Phase 0（内核启动解耦与元数据探针）**（`21869498`）：
  - 在 `ygopro` 内核新增 `--version-json`、`--workdir <path>`、`--userdata <path>`、`--assets <path>` 四个跨平台参数，不传新参数时 100% 保持原有 `./` 覆盖安装行为。
  - 修复 macOS 下 `irr::createDeviceEx()` 篡改工作目录的问题（传入 `--workdir` 时跳过 `FixMacOSBundleWorkingDirectory()` 并在初始化后切回 `custom_workdir`）；`initUtils()` 在 `--workdir` 模式下不再向只读资源快照创建空目录。
  - 扩大卡组/录像/字体/截图相关路径缓冲区至 `1024`，Windows `--version-json` 使用 `WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), ...)` 稳定兼容 GUI 子系统。
  - 在双平台 CI 中新增 `--version-json` 自动化冒烟验收。
- **撰写并上传独立客户端蓝图与进度文档**：[docs/STANDALONE_CLIENT_PROGRESS.md](docs/STANDALONE_CLIENT_PROGRESS.md)。

## 当前云编译状态
- **Windows（Build Windows Only）**：Run `51512918507`（`21869498`）**通过（success）**，4m53s，`--version-json` 实机冒烟通过（`x86_64`, `sse2`）。
- **macOS Universal**：Run `51512937488`（`21869498`）**通过（success）**，17m18s，`--version-json` 实机冒烟通过（`macos`, `sse2` on Intel runner）。

## 未解决问题与下一步计划
- 下一步启动 **Phase 1**：在 `launcher/` 搭建 Tauri v2（Rust + Web/TS）独立启动器骨架、实现 MyCard 官方资源增量同步、老用户数据一键导入与 `system.conf` 可视化设置，并打通 Windows + macOS 双平台启动器构建流水线。
