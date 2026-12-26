# 开发进度交接（PROGRESS）

更新时间：2026-12-27

## 当前版本：HTmod `v1.25` / 独立启动器 `v1.0.0`
- 已将独立启动器（原 `v0.1.0 → v0.2.16` 全部迭代）正式整合为 **`Update 1.25`**（Release tag: `1.25`），详细变更见 [HTMOD_CONTEXT.md](HTMOD_CONTEXT.md)。
- 本阶段已完成并实机验收的核心里程碑：
  - **独立跨平台启动器 v1.0.0**：Tauri v2（Rust + React/TS）暗色毛玻璃界面，支持三轨独立增量更新、Ed25519 签名热更、Windows 静默自更新、游戏设置推荐值与数据目录隔离；
  - **MyCard 竞技与 BO3 战绩跟踪**：登录态常驻保持、全月 D.P. 平滑走势、赛后联动动效、双方起手与系列识别、对手卡组导出；
  - **卡组与录像增强**：视口锁定双栏、卡组分类管理、录像双侧起手迷你图与搜索、子目录分类与 `MyCard匹配` 自动归类、编辑卡组/单录像退出直返桌面；
  - **社区大厅与自选起手练习**：默认服务器与双向规则助手（含 `NF`）、MyCard 房间密码编码修复、平滑观战退出、离线跨平台「自选起手练习」（无手坑模式 / 自动手坑模式、60 张卡组、含多多迷宝三兄弟与增殖的Z 等 7 种手坑开关）；
  - **内核稳定性修复**：`ExtractOpeningHands()` 改纯内存 `mtrandom` 根除 `0xc0000409` 崩溃，练习模式秒退并隔离战绩遥测。

## 构建与发布状态
- 正在执行 **Windows + macOS Universal** 双平台 CI 与 `release-standalone.yml` 合包（`target_platform=both`, `release_version=1.25`, `macos_runner_os=macos-15`）。
- 合包通过后将发布至 GitHub Release **`1.25`（`Update 1.25`）** 并执行离线签名（`.\scripts\sign-release.ps1 -ReleaseTag 1.25`）。
