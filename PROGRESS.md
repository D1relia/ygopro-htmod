# 开发进度交接（PROGRESS）

更新时间：2026-12-24 18:09

## 本次已完成
- **Phase 1.1 & 1.2 实机打磨**（`77009b95`、`5b3c543d`）：
  - 启动器窗口自适应桌面工作区（`work_area` × 84% 居中显示），紧凑化标题栏/侧边栏/卡片间距；
  - 侧边栏重排为 4 项：`决斗主页 / 游戏设置 / 控制台 / 日志诊断`（首次默认进「控制台」）；
  - 1:1 对齐 HTmod 内核默认配置（`resolution_preset=0`、`field_spell_alpha=45`、`sound/music_volume=50`、`auto_save_replay=0`、`confirm_card_select=true`、`ask_mset=1`）；
  - 超先行卡默认开启并启动时自动检查同步；修复 `reusing` 单线程双倍读盘与 0% 假死进度条；对齐开关行高度并去除多余副标题。
- **Phase 2 完整落地（2A 原生 Rust 覆写层 + 2B Ed25519 签名热更与镜像测速）**（`77229b5a`）：
  - 仓库外生成 Ed25519 密钥对（`%USERPROFILE%\.htmod-release\`），内置公钥 Hex 并新增 `scripts/sign-release.ps1/.sh`；
  - 原生 Rust 移植 `sc_overlay.rs`（630 行校对词表 + 三级异画优先级 + 引用替换）与 `pics_overlay.rs`（8 并发自适应 QPS + WebP→400px JPG + 取消保进度 + `.ypk` 原子打包）；
  - 新增 `self_update.rs`（Ed25519 强制验签、`core`/`assets` 版本池差分热更与回滚、启动器安装包校验拉起、GitHub 国内镜像测速与自定义前缀）；
  - `kernel.rs` 支持按序无损挂载 `--expansions`（正式 → 先行 → 卡图 → 简中官译），`release-standalone.yml` 新增 `assemble-update-bundle` 产物打包。

## 当前云编译状态
- **Phase 2 Fast CI**（Run `51561763986`，`77229b5a`）：
  - **`windows-2022`**：**通过（success，3m06s）** — TS 检查、Vite 打包、全部 Rust 单测（含 Ed25519 OpenSSL 向量、SQLite 三级译名、`.ypk` 封装）及 `cargo check` 全绿。
  - **`macos-15-intel`**：排队中（此前 `77009b95` 的 macOS Fast CI `51555657782` 已通过）。
- **Phase 2 Windows NSIS + Update Bundle**（Run `51562443513`）：构建中，已交由后台 `Gemini Helium (Medium)` 子 Agent 跟进并下载至 `bin/standalone-nsis/` 与 `bin/update-bundle/`。

## 下一步计划
- 验收 Phase 2 Windows NSIS 安装包（简中官译、OCG/简中卡图、镜像测速与签名校验）；
- 错峰触发 `release-standalone.yml`（`target_platform=macos`）完成 macOS Universal DMG 验收；
- 规划并启动 **Phase 3（MyCard 竞技匹配 + 社区服大厅）**。
