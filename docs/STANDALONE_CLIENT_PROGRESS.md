# YGOPro-HTmod 独立客户端技术蓝图与开发进度

> 更新时间：2026-12-25 23:38  
> 当前阶段：**Phase 1–3 + 原生 BO3 战绩跟踪 + Windows 静默自更新 + 「卡组与录像」视口锁定与分类管理全部落地；线上 Release `1.24 (Latest)` 已签发上线 **`v0.2.7`**（`htmod-1.24-4022aff4`）**。

---

## 一、总体架构与技术选型（Windows + macOS）

核心策略：**保留现有原生 C++ / Irrlicht HTmod 决斗内核**（Modern UI、3D 攻击动作与导光双翼、高清贴图、双平台静态编译），在外层构建一套轻量化跨平台启动器，接管「游戏资源增量更新 + 本体签名热更 + HTmod 覆写层 + MyCard 竞技匹配与社区服大厅」。

### 1. 分层架构
- **Launcher 层（推荐 Tauri v2：Rust 后端 + Web/TS 前端）**
  - 安装增量体积约 5–10 MB（复用系统 WebView2 / WKWebView），原生支持 Windows + macOS Universal。
  - 前端延续 HTmod 视觉规范（冰青蓝 `#38BDF8`、亮绯赤 `#FB5A68`、深石板底 `#0F172A`）。
  - Rust 核心 crates：`reqwest`（rustls）、`zstd` / `tar` / `zip`、`sha2`、`ed25519-dalek`、`rusqlite`、`keyring`（Win DPAPI / macOS Keychain）、`fs2`（目录会话锁）。
  - 可顺手取代现有 PyInstaller Python 更新器，根治 macOS Apple Silicon 依赖 Rosetta 2 运行更新器的问题。
- **Kernel 层（现有 C++ `ygopro`）**
  - 通过 `--workdir` / `--userdata` / `--assets` / `--expansions` / `-j` 等参数由 Launcher 干净托管。
  - 保留无新参数时 100% 向后兼容的 `./` 覆盖安装行为。

### 2. 双平台目录隔离规范

| 用途 | Windows | macOS | 更新策略 |
| :--- | :--- | :--- | :--- |
| **外层固定入口** | `%LOCALAPPDATA%\HTmod\HTmod.exe` | `/Applications/HTmod.app` | 极少更新（安装器替换） |
| **内核版本池** | `%LOCALAPPDATA%\HTmod\versions\<build>\` | `~/Library/Application Support/HTmod/versions/<build>/` | 签名组件增量 + `current.json` 原子切换（保留当前版 + 上一可用版） |
| **游戏资源快照** | `%LOCALAPPDATA%\HTmod\resources\snapshots\<hash>\` | `~/Library/Application Support/HTmod/resources/snapshots/<hash>/` | MyCard 官方协议增量更新 + `active.json` 原子切换 |
| **HTmod 覆写层** | `%LOCALAPPDATA%\HTmod\overlays\` | `~/Library/Application Support/HTmod/overlays/` | `sc_official` + `jp_pics.ypk` / `sc_pics.ypk`（按需开关，无损挂载） |
| **玩家私有数据** | `%LOCALAPPDATA%\HTmod\userdata\` | `~/Library/Application Support/HTmod/userdata/` | `deck/`、`replay/`、`system.conf`、`screenshots/`、`error.log` |

> macOS 将动态更新的内核放在 `~/Library/Application Support/HTmod/` 下，避免修改 `/Applications/HTmod.app` 包体导致签名失效或 Gatekeeper 重复拦截。

### 3. 三轨独立增量更新与联机模块（借鉴 `SideraYGO` 设计思路）
- **轨道 A（游戏基础资源）**：对接 MyCard 官方资源协议（`*.moecube.com` `/apps.json`、`/checksums/ygopro/...` 与增量打包接口），支持 HTTP 206 断点续传与 Zstd 解包，严格拒绝路径穿越/符号链接/硬链接，仅安装白名单资源，绝不写入上游 EXE/DLL/`system.conf`。
- **轨道 B（HTmod 本体热更）**：拆分为 `core-<os>.zip`、`assets.zip`、`launcher-<os>.zip`，开发者本机持有 **Ed25519 私钥**签署清单（公钥内置客户端，私钥永不上 GitHub）。下载解包至新 `versions/<build>/` 后执行 `ygopro --version-json` 隔离自检，通过才原子切换 `current.json`。
- **轨道 C（HTmod 特色覆写层）**：将 [installer/sc_updater.py](../installer/sc_updater.py) 与 [installer/pics_updater.py](../installer/pics_updater.py) 能力移植到 Rust，继续直连 YGOCDB / 百鸽 CDN 做增量同步，通过 `--expansions` 顺序无损切换。
- **MyCard 竞技与社区服模块**：对接 `https://sapi.moecube.com:444/`（`accounts/signin` → `accounts/authUser` → `Basic` 长轮询 `ygopro/match?arena=athletic&locale=zh-CN` → 公开接口 `ygopro/arena/history` 查分与战绩）；Token 经 `keyring` 加密存储，匹配成功后通过 `-j` 参数拉起 HTmod 内核进房（复用 v1.24 已修复的 `wHostPrepare` Resize 逻辑）。

---

## 二、Phase 0 已完成记录（内核启动解耦与元数据探针）

- **提交记录**：`21869498` (`feat(core): add --workdir, --userdata, --assets and --version-json flags`)
- **改动规模**：14 个文件，`+497 / -195`

### 1. 新增跨平台 CLI 参数

| 参数 | 作用 |
| :--- | :--- |
| `--version-json` | 无窗口/无 GPU 极速输出 JSON 元数据并以 `0` 退出，供启动器升级前隔离自检。Windows 下走 `WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), ...)` 稳定兼容 GUI 子系统。 |
| `--workdir <path>` | 在 `Game::Initialize()` 前显式切换工作目录至纯净游戏资源快照根目录；macOS 下跳过 `FixMacOSBundleWorkingDirectory()` 并在 `irr::createDeviceEx()` 后重新切回 `custom_workdir`；`initUtils()` 不再向只读快照创建空目录。 |
| `--userdata <path>` | 将 `system.conf`、`system_user.conf`、`load-once.conf`、`error.log`、`deck/`、`replay/`、`screenshots/` 全部路由至独立用户目录，相关路径缓冲区扩容至 `1024`。 |
| `--assets <path>` | 可选的 HTmod 专属资源覆写目录，优先加载 `<assets>/textures/...` 与 `<assets>/fonts/...`，缺失自动回退 CWD，且不污染 `system.conf` 中的字体路径。 |

#### 启动器调用示例
```text
ygopro --workdir <resources/active/official> \
       --userdata <userdata> \
       --assets <htmod_assets> \
       --expansions <resources/active/official/expansions> \
       --expansions <resources/active/prerelease> \
       --expansions <overlays/enabled...> \
       -n <username> -h <address> -p <port> -w <password> -d <deck> -j
```

### 2. 涉及文件清单
- 核心配置与路径层：[gframe/config.h](../gframe/config.h)、[gframe/file_system.h](../gframe/file_system.h)、[gframe/file_system.cpp](../gframe/file_system.cpp)（兼容 C++14）
- CLI 与启动探针：[gframe/gframe.cpp](../gframe/gframe.cpp)
- 游戏配置、字体与目录路由：[gframe/game.h](../gframe/game.h)、[gframe/game.cpp](../gframe/game.cpp)、[gframe/image_manager.cpp](../gframe/image_manager.cpp)
- 卡组与录像用户数据路由：[gframe/deck_manager.h](../gframe/deck_manager.h)、[gframe/deck_manager.cpp](../gframe/deck_manager.cpp)、[gframe/deck_con.cpp](../gframe/deck_con.cpp)、[gframe/replay.cpp](../gframe/replay.cpp)、[gframe/menu_handler.cpp](../gframe/menu_handler.cpp)
- 双平台 CI 冒烟验收：[.github/workflows/build-win.yml](../.github/workflows/build-win.yml)、[.github/workflows/build-macos.yml](../.github/workflows/build-macos.yml)

### 3. 双平台云编译与 `--version-json` 实机验收

| 平台 | Workflow / Run ID | 结果 | 实机输出 |
| :--- | :--- | :--- | :--- |
| **Windows x64 (`sse2`)** | `Build Windows Only` / `51512918507` | **success**（4m53s） | `{"app":"YGOPro-HTmod","htmod_version":"1.24","pro_version":4962,"pro_version_hex":"0x1362","platform":"windows","arch":"x86_64","simd":"sse2","capabilities":["workdir","userdata","assets","expansions","version_json"]}` |
| **macOS Universal** | `Build macOS Universal` / `51512937488` | **success**（17m18s） | `{"app":"YGOPro-HTmod","htmod_version":"1.24","pro_version":4962,"pro_version_hex":"0x1362","platform":"macos","arch":"x86_64","simd":"sse2","capabilities":["workdir","userdata","assets","expansions","version_json"]}` |

> 注：macOS 发行包内 `ygopro` 为 Universal (`arm64 + x86_64`)，本次在 `macos-15-intel` Runner 上运行时输出 `arch: "x86_64", simd: "sse2"`；在 Apple Silicon Mac 上会运行 `arm64` 切片并输出 `arch: "arm64", simd: "neon"`。

---

## 三、后续分期计划

### Phase 1：独立启动器 MVP + 游戏资源增量更新（Windows 已实机验收，macOS 待错峰合包）
- [x] 在仓库根目录新建 `launcher/`（Tauri v2 + React/TS + Vite + 模块化原生 CSS 工程骨架，新增 `build-launcher-check.yml` 轻量校验 CI 与 `release-standalone.yml` 双平台 NSIS/DMG 合包工作流）
- [x] 复刻 HTmod 暗色毛玻璃 UI 框架（无边框自绘标题栏 + 左侧 4 项导航：决斗 / 游戏设置 / 控制台 / 日志诊断，首次启动默认控制台）
- [x] Rust 实现 MyCard 官方资源协议（实测打通 `sapi.moecube.com:444` `/apps.json` + `/release/update/checksums/...` + `POST /release/update/update/...` Metalink v4 XML，支持官方正式包 + 默认开启超先行卡 `ygopro-super-pre`、HTTP 206 断点续传、多镜像回退、Zstd+Tar 安全白名单解包、8 线程本机萌卡只读复用、硬链接快照 + `active.json` 原子切换、`fs2` 锁与进程跟踪）
- [x] 实现「老用户数据一键导入」（仅复制 `deck/` 与 `replay/`，不导入 `system.conf`，同名跳过）、可视化 `system.conf` 保序增量设置页（1:1 对齐 `gframe/game.h` 推荐值，含 `ask_mset` 盖放二次确认与自定义数据目录自动迁移校验）
- [x] 保留兼容入口：「轻量同步当前 HTmod 内核、贴图与字体到本机已有 MyCard」（macOS 自动执行 `xattr -cr` + ad-hoc 重签名）
- [x] Windows NSIS 安装包实机联调验收通过
- [ ] 待完成：错峰触发 `release-standalone.yml`（`target_platform=macos`）完成 macOS Universal DMG 合包与实机验收

### Phase 2：本体签名增量更新 + 原生 Rust 覆写层（Windows 已实机验收，macOS 待错峰合包）
- [x] 在仓库外生成正式 Ed25519 密钥对（`%USERPROFILE%\.htmod-release\`），客户端仅内置 32 字节公钥 Hex 并通过真实 OpenSSL 签名测试向量单测校验
- [x] 新增跨平台一键签名脚本：`scripts/sign-release.ps1`（已修复 `openssl` stdout 污染） / `scripts/sign-release.sh`
- [x] 新增云端秒传工作流：`.github/workflows/publish-update-bundle.yml`（8s 完成 Release 资产上传，配合本地 3s 离线签名）
- [x] 实现 `versions/<build>/` 版本池、Ed25519 强制验签、组件差异下载、`--version-json` 隔离自检、`current.json` 原子切换与一键回滚
- [x] 实现 Windows 启动器无弹窗静默自更新与自动重启（`Setup.exe /S` + 隐藏 PowerShell 交接进程），启动时自动检测新版本并在「控制台」亮起 `新版本` 徽标
- [x] 将 `sc_updater.py` 与 `pics_updater.py` 完整移植为启动器内置 Rust 服务（[sc_overlay.rs](../launcher/src-tauri/src/sc_overlay.rs)、[pics_overlay.rs](../launcher/src-tauri/src/pics_overlay.rs)），已完成卡图断点续传/去重修复（`59d66afd`）及 `curated_setnames.txt` 字面量 `\t` 根治与启动自愈（`cb15c60b`）
- [x] 内置多组 GitHub 国内镜像测速选线与自定义镜像前缀设置；`release-standalone.yml` 新增 `assemble-update-bundle` job 产出 `core-*.zip` / `assets.zip` / `manifest.json`
- [x] Windows 端到端签名热更闭环实机验收通过（Release `1.24`，含 `v0.1.0 → v0.2.0 → v0.2.1`）
- [ ] 待完成：macOS Universal DMG 合包验收

### Phase 3：MyCard 竞技模块 + 社区服大厅（Windows 已实机验收，macOS 待错峰合包）
- [x] 保持 4 项侧边栏不变，采用 3 子页签：`匹配对战 / 社区大厅 / 卡组与录像`，右上角独立常驻 MyCard 资料卡（头像、昵称、D.P.、排名、胜率、胜/负/平）
- [x] 实现 MyCard 登录（`accounts/signin` → `authUser`，`keyring` 加密存储 Windows DPAPI / macOS Keychain）、竞技/娱乐匹配长轮询（`Basic` 鉴权 + 即时取消）与 `-j` 自动拉起 HTmod 内核进房
- [x] 接入 `ygopro/arena/user` 与 `ygopro/arena/history` 展示 D.P.、排名、胜率、内联 SVG 当月 D.P. 走势图（专注当前账号）与近期 20 场战绩
- [x] 内置 MyCard 娱乐服 / 超先行服 / 竞技观战（实时 WebSocket 房间流，支持筛选、加入/观战）+ 233服 / 233先行服 + 自定义 SRVPro 服务器 + 可视化建房与 WindBot 人机对练
- [x] 完整读取 `userdata/deck/`（含子分类）+ `lflist.conf` 别名感知实时禁卡表校验与一键编辑；读取 `userdata/replay/` 按时间倒序搜索播放
- [x] Windows 10/11 实机端到端验收通过
- [ ] 待完成：macOS Universal DMG 错峰构建与验收

### Phase 3.5：决斗页深度重构、原生 BO3 战绩跟踪与 `v0.2.x` 迭代
- [x] **窗口与排版加固**（`61768e93` / `699f6938` / `b678921d`）：定名为「决斗」，统一双栏 `1.02fr / 0.98fr` 网格消除顶部错缝，默认窗口 `1120 × 700`（工作区 `0.88` 钳位，`960px` 折叠断点），视口自适应战绩滚动与 PT 走势图
- [x] **原生 BO3 战绩跟踪模块**（`1f144117`，`v0.2.1`）：
  - C++14 内核 [match_telemetry.h](../gframe/match_telemetry.h) / [match_telemetry.cpp](../gframe/match_telemetry.cpp) + `Replay::LoadFromMemory` + [duelclient.cpp](../gframe/duelclient.cpp) 5 个只读观察点，零观战/不开自动录像自动写入 `userdata/match_telemetry.jsonl`（G1/G2/G3 先后攻、胜负、双方 5 张起手、完整主/额外卡组）
  - Rust [match_tracker.rs](../launcher/src-tauri/src/match_tracker.rs)（`lzma-rs`）实现历史 `.yrp`/`.yrp2` 回溯解析与 `MT19937` 起手还原、离线系列名识别（过滤泛用手坑 + 双轴拼接）、`match_overrides.json` 编辑持久化、本地卡图 Base64 预览与对手卡组 `.ydk` 导出
  - React BO3 毛玻璃战绩卡片流、[MatchDetailModal.tsx](../launcher/src/components/MatchDetailModal.tsx)、[MatchEditModal.tsx](../launcher/src/components/MatchEditModal.tsx)
- [x] **`v0.2.2` 修复与配色收敛**（`cb15c60b` / `d8fa211c`）：根治 `curated_setnames.txt` 574 处字面量 `\t` + `sc_overlay.rs` 启动自动修复 `strings.conf`/`sc_official.cdb`；移除「隐藏」按钮；统一深色边框 + `2.5px` 左侧胜负条 + 低饱和信息层
- [x] **NSIS 目录权限前置校验（方案 A）**（`a9909b96` / `9890a16e`）：新增 UTF-8 BOM [hooks.nsh](../launcher/src-tauri/windows/hooks.nsh)（`NSIS_HOOK_PREINSTALL` 写权限探测，不可写时中文弹窗提示改选普通目录并中止，静默更新 `/S` 自动回退交互提示），在 [tauri.conf.json](../launcher/src-tauri/tauri.conf.json) 注册 `installerHooks`
- [x] **简中官译 `cards.zip` 预打包与四级离线兜底**（`a9909b96` / `9890a16e`）：[release-standalone.yml](../.github/workflows/release-standalone.yml) 在 Windows/macOS 安装包及共享 `assets.zip` 预下载 `cards.zip`；[sc_overlay.rs](../launcher/src-tauri/src/sc_overlay.rs) 与 [lib.rs](../launcher/src-tauri/src/lib.rs) 增加 2 次 MD5 探测、3 次独立连接重试及「本地缓存 → 活跃内核 `assets` → 安装包 `bundled/assets` → 本机萌卡 `expansions`」自动兜底 + 单测
- [x] **决斗页 5 项界面与交互优化**（`fb0d9424`）：宽屏视口锁定消除默认/缩小窗口右侧多余滚动条；收紧子标签与标题行间距；重构当月单调三次平滑走势图（4 格统计摘要 + `ResizeObserver` 自适应）；卡组选择改为「分类 → 卡组」两联；[tokens.css](../launcher/src/styles/tokens.css) 与 [components.css](../launcher/src/styles/components.css) 强制 `font-family: inherit` + `color-scheme: dark` + 自绘下拉箭头根治宋体
- [x] **卡组记忆、全月 D.P. 分页走势、`PT → D.P.` 规范与赛后联动动效**（`4626b81f` / `f630a2db` / `e9048871`，已签发 **`v0.2.3`**）：
  - 新增 `set_last_arena_deck_cmd` 持久化并同步内存态，切分类/切页签/重启不重置；
  - [mycard_arena.rs](../launcher/src-tauri/src/mycard_arena.rs) 自动分页拉取当月全部对局（上限 20 页 / 2000 场），[match_tracker.rs](../launcher/src-tauri/src/match_tracker.rs) 仅按最近 20 场解压 `.yrp`；大样本（`>60` 场）自动隐藏普通圆点并改用全区十字准星最近点吸附；
  - 主子标签改「匹配对战」、模式按钮改「竞技匹配」、全 UI 展示文本 `PT` 统一改为 `D.P.`；
  - 监听子进程退出发出 `game-exited` 并温和聚焦主窗，自动阶梯轮询结算并联动触发：资料卡四项数字滚动 + 差值飘字脉冲、最新战报卡片置顶滑入扫光、走势图新线段延伸绘制 + 终点双层扩散光环
- [x] **登录态跨页签保持 + 配置与安装目录同夹**（`3ae1d28f`，已签发 **`v0.2.4`**）：`mycard_restore_session_cmd` 优先返回内存会话、`App.tsx` 使用 `display: contents / none` 保持 `PlayPage` 常驻；Windows 下 `config.rs` 在安装目录可写时默认将 `launcher_config.json` 与数据目录放在安装文件夹内（老用户自动迁出配置并保留原 `data_root`）
- [x] **「卡组与录像」视口锁定、分类筛选与管理**（`5d314e93` / `c5d42468` / `4022aff4`，**`v0.2.5 → v0.2.7`**）：
  - 补齐 `play-page--fit` 与 `.dr-split` `grid-template-rows: minmax(0, 1fr)`，小窗与全屏均无底边截断；
  - 新增 `卡组分类 → 卡组名` 联动筛选、安全批量删除（卡组/录像）；
  - `多选` 升级为 **`管理`**，新增卡组分类完整管理（新建/重命名/删除分类移回未分类、勾选卡组一键移动到分类）
- **最新状态**：线上 Release `1.24 (Latest)` 已签发上线 **`v0.2.7`**（Build [`51808172935`](https://github.com/D1relia/ygopro-htmod/actions/runs/51808172935)，Publish [`51809358108`](https://github.com/D1relia/ygopro-htmod/actions/runs/51809358108)，`manifest.json.sig` 自验通过）
- [ ] 待完成：实机验收 `v0.2.7` 卡组分类管理；按需继续优化「卡组与录像」/「社区大厅」；错峰补跑 macOS Universal DMG

---

## 四、不可触碰的工程红线
1. **Windows 指令集**：[.github/workflows/build-win.yml](../.github/workflows/build-win.yml) 必须锁定 `--use-simd=sse2`，严禁改回 `--use-simd=avx2`。
2. **macOS 兼容性**：[.github/workflows/build-macos.yml](../.github/workflows/build-macos.yml) 必须保持 Universal (`arm64 + x86_64`)、`-mmacosx-version-min=11.0`、零非系统动态库依赖，且热更组件禁止修改 `.app` 内部签名。
3. **经典模式向后兼容**：不传 `--workdir` / `--userdata` / `--assets` 时，必须保持原有 `./` 行为 100% 不变；严禁改动非 `modern_ui` 经典界面分支与已锁死的攻击动作规范（详见 [HTMOD_CONTEXT.md](../HTMOD_CONTEXT.md)）。
