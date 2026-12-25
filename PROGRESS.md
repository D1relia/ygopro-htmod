# 开发进度交接（PROGRESS）

更新时间：2026-12-25 15:04

## 本次已完成（家里 PC）
- **NSIS 目录权限前置校验（方案 A）**（`a9909b96` / `9890a16e`）：
  - 新增 UTF-8 BOM `launcher/src-tauri/windows/hooks.nsh`（`NSIS_HOOK_PREINSTALL` 写权限探测，不可写时中文弹窗提醒改选普通目录并中止；静默更新 `/S` 自动中止并回退交互提示）；
  - 在 `launcher/src-tauri/tauri.conf.json` 注册 `installerHooks`。
- **简中官译 `cards.zip` 下载重试 + 四级离线兜底**（`a9909b96` / `9890a16e`）：
  - `.github/workflows/release-standalone.yml` 在 Windows/macOS 安装包及共享 `assets.zip` 三个阶段预下载 `cards.zip`（3 次重试）；
  - `sc_overlay.rs` 与 `lib.rs` 新增 2 次 MD5 探测、3 次独立连接重试（附错误链日志），联网失败按「本地缓存 → 活跃内核 `assets` → 安装包 `bundled/assets` → 本机萌卡 `expansions`」自动跳过损坏文件优雅回退，并补充单测。
- **决斗页 5 项界面与交互优化**（`fb0d9424`）：
  - 宽屏双栏启用视口锁定，消除默认/缩小窗口右侧多余滚动条；
  - 收紧「匹配对战 / 社区大厅 / 卡组与录像」与上方标题行间距；
  - 走势图重构为当月单调三次平滑曲线 + 4 格统计摘要 + `ResizeObserver` 自适应；
  - MyCard 匹配卡组升级为「卡组分类 → 卡组」两联选择；
  - `tokens.css` / `components.css` 补充 `color-scheme: dark`、`font-family: inherit` 与自绘下拉箭头，根治下拉框回落宋体。
- **卡组持久化、全月 D.P. 分页走势、全 UI `PT → D.P.` 规范与赛后联动动效**（`4626b81f` / `f630a2db`）：
  - 新增 `set_last_arena_deck_cmd` 与内存态同步，切分类/切页签/切侧边栏/重启均记住选中卡组；
  - `mycard_arena.rs` 通过 `page` + `page_num=100` 自动分页拉完当月全部对局（跨月或达 `total` 即停，安全上限 20 页 / 2000 场），`match_tracker.rs` 仅按最近 20 场解压 `.yrp` 保持流畅；大样本（`>60` 场）自动隐藏普通圆点并改用全区十字准星最近点吸附；
  - 主子标签改为「匹配对战」、模式切换改为「竞技匹配」、全 UI 展示文本 `PT` 统一改为 `D.P.`；
  - `locks.rs` / `kernel.rs` / `lib.rs` 监听子进程退出发出 `game-exited` 并温和恢复聚焦主窗；前端自动阶梯轮询结算并联动触发：资料卡四项数字滚动 + 差值飘字脉冲、最新战报卡片置顶滑入扫光、走势图新线段延伸绘制 + 终点双层扩散光环。

## 当前云编译与线上发布状态
- **最新提交 `f630a2db`**：
  - `release-standalone.yml` (Windows)：Run `51646846962` **通过（success，8m56s）**，已产出新版 Windows NSIS 安装包与热更组件包；
  - `Build Launcher Check (Fast CI)`：Run `51646844484` `windows-2022` **通过（success，1m59s）**；`macos-15-intel` 因 GitHub 托管 Runner 池排队满 15m 超时未分配机器（非代码问题）。
- **GitHub Release `1.24 (Latest)`**：当前线上已签名包仍为 **`v0.2.2`（`6038bc4c`）**（因家里 PC 无 Ed25519 私钥，本次 `f630a2db` 尚未升版本号并签发上线）。

## 到店里 PC 后的待办计划
1. 换机后 `git pull` 拉取最新代码；
2. 实机验收最新 Windows 安装包（Run `51646846962`）：NSIS 权限提示、简中官译离线兜底、卡组记忆、当月全量 D.P. 走势（140 场）、`D.P.` 文案与实打一场 BO3 退回主界面的联动入场动效；
3. 确认无问题后，将启动器版本号从 `0.2.2` 升至 **`0.2.3`**（`launcher/package.json`、`launcher/src-tauri/Cargo.toml`、`launcher/src-tauri/tauri.conf.json`），重新运行 `release-standalone.yml` → `publish-update-bundle.yml` → 在店里用 `%USERPROFILE%\.htmod-release\ed25519_private.pem` 运行 `.\scripts\sign-release.ps1 -ReleaseTag 1.24` 正式签发，实测 `v0.2.2 → v0.2.3` 无弹窗静默自更新；
4. 错峰触发 `release-standalone.yml`（`target_platform=macos`）完成 macOS Universal DMG 构建与验收。
