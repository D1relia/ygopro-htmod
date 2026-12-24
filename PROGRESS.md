# 开发进度交接（PROGRESS）

更新时间：2026-12-24 23:39

## 今日已完成
- **Phase 1 / 1.1 / 1.2 / 2 / 3 全部在 Windows 实机验收通过**（含 MyCard 资源 + 超先行卡增量同步、Ed25519 签名热更闭环、简中官译/高清卡图覆写、MyCard 竞技匹配与社区大厅、卡组禁卡表校验与录像）。
- **卡图断点续传修复**（`59d66afd`）：`pics_overlay.rs` 合并 `_cache/` 与 `.ypk` ID、8 位正式卡缺失签名时回填跳过、`all_meta_ok` 无图直跳并补齐单测。
- **「决斗」页重构与窗口排版加固**（`61768e93` / `699f6938` / `b678921d`）：
  - 页面与侧边栏定名为「决斗」，移除冗余版本角标，移除查询其他 ID 功能；
  - 右上角独立常驻 MyCard 资料卡（头像、昵称、PT、排名、胜率、胜/负/平），切换子页签不消失；
  - 竞技匹配双栏等宽对齐（`1.02fr / 0.98fr`），消除顶部错缝与空隙；
  - 默认窗口调整为 `1120 × 700`（动态工作区 `0.88` 钳位，`960px` 单栏断点），修复子标签折行、战绩时间列裁切与小窗 PT 走势图纵向裁切。
- **Windows 启动器静默自更新 + 云端秒传发布**（`b678921d` / `144c6f20` / `b676192a`）：
  - 验签通过后隐藏调用 PowerShell 等待退出 → `Setup.exe /S` 无弹窗覆盖 → 自动重启（`v0.2.0` 起生效），启动时自动检测更新并在「控制台」显示 `新版本` 徽标；
  - 新增 `.github/workflows/publish-update-bundle.yml` 实现云端同区秒传 Release 资产（8s 完成），并修复 `scripts/sign-release.ps1` 的 `openssl` stdout 污染返回值问题。
- **原生 BO3 战绩跟踪模块（`v0.2.1`）**（`1f144117`）：
  - C++14 内核直采 `gframe/match_telemetry.h/.cpp` + `Replay::LoadFromMemory` + `duelclient.cpp` 5 个只读观察点，零观战/不开自动录像也毫秒级写出 `userdata/match_telemetry.jsonl`（G1/G2/G3 先后攻、胜负、双方 5 张起手、完整主/额外卡组）；
  - Rust `match_tracker.rs`（`lzma-rs`）实现历史 `.yrp`/`.yrp2` 回溯解析与 `MT19937` 起手还原、离线 `cards.cdb` + `curated_setnames.txt` 泛用过滤与单/双轴系列识别、`match_overrides.json` 手动覆盖、本地高清卡图 Base64 预览与对手卡组 `.ydk` 导出；
  - 前端 `ArenaTab.tsx` 升级为 BO3 战绩卡片流，新增 `MatchDetailModal.tsx`（起手卡图、完整卡组折叠、录像回放、导出对手卡组）与 `MatchEditModal.tsx`。
- **`v0.2.2` 修复与打磨**（`cb15c60b` / `d8fa211c`）：
  - 修复 `launcher/src-tauri/data/curated_setnames.txt` 中全部 574 处字面量 `\t` 污染（替换为真实 Tab `0x09`）；
  - `sc_overlay.rs` 加固解析并新增启动自愈 `repair_polluted_sc_overlay_if_needed`，启动时自动修复已有 `sc_official/strings.conf` 与 `sc_official.cdb` 描述残留；
  - `match_tracker.rs` 解析兼容 `\t` / `\\t` / `|` 并补单测；
  - 移除战绩卡「隐藏」按钮，重构为统一深色边框 + `2.5px` 左侧胜负条 + 低饱和信息层（仅 D.P. 着红/绿）。
  - 修复 `cb15c60b` 的 Rust `E0597`（`sc_overlay.rs:706` 补齐分号）。

## 当前云编译与线上发布状态
- **线上 GitHub Release `1.24 (Latest)`**：当前为已签名 **`v0.2.1`**（`build_id: htmod-1.24-1f144117`，已实机验通）。
- **`v0.2.2`（`d8fa211c`）**：Fast CI（`windows-2022`）与 `release-standalone.yml` 正在运行中（由当前会话的 `Gemini Helium (Medium)` 子 Agent 盯盘）。若回家拉取时还未发布 `v0.2.2`，只需用产出的 `release-standalone.yml` Run ID 触发 `publish-update-bundle.yml` + 本机运行 `.\scripts\sign-release.ps1 -ReleaseTag 1.24` 即可完成签发。

## 回家后待办（换机后）
1. 确认/完成 `v0.2.2` 云端发布与签名，实机测试 **`v0.2.1 → v0.2.2` 无弹窗静默自更新重启**；
2. 验证游戏内卡片/字段与启动器战绩卡组识别中不再出现 `\t + 原日文`，验收新战绩卡片配色与去除「隐藏」按钮后的观感；
3. 用新内核实打一场 BO3 竞技匹配，验证 `HT自动` 精确采集 `G1/G2/G3` 先后攻、胜负与双方起手；
4. 错峰触发 `release-standalone.yml`（`target_platform=macos`）完成 macOS Universal DMG 构建与验收。

> **双机签名提示**：Ed25519 私钥位于仓库外的 `%USERPROFILE%\.htmod-release\ed25519_private.pem`（严禁提交 Git）；如需在家里 PC 签署 Release，请通过安全方式同步该私钥文件。
