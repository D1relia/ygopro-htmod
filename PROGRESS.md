# 开发进度交接（PROGRESS）

更新时间：2026-12-16 23:05

## 本次已完成
- **清理仓库与 `.gitignore`**：取消误暂存的 Python `.pyc` 缓存并新增 `__pycache__/`、`*.pyc` 忽略规则。
- **macOS 兼容性修复与构建流水线升级**（`e296cd90`、`235d333e`、`ea951a72`、`ad9170d8`）：
  - [gframe/game.cpp](gframe/game.cpp)：修复 macOS 下 `ApplyResolutionPreset` 未调用 `device->setWindowSize` 导致窗口与视口错位的问题；为 `use_d3d` 增加 `#ifdef _WIN32` 保护避免非 Windows 平台初始化崩溃。
  - [premake5.lua](premake5.lua) & [premake/miniaudio/premake5.lua](premake/miniaudio/premake5.lua)：显式强制 `-mmacosx-version-min=11.0`（修复 `minos 15.0` 导致 macOS 11~14 无法启动的隐患）；修复 Clang SSE2 模式下 Opus `pitch_avx.c` 编译错误，使 Intel `x86_64` 切片完整兼容老款 Intel Mac。
  - [.github/workflows/build-macos.yml](.github/workflows/build-macos.yml)：将原版 `ygopro.app` 完整备份到 `.app` 外部（`.htmod_backup/official_app_bundle`）确保卸载后签名 100% 完整；补充 M 芯片缺失 Rosetta 2 时的更新器引导提示；增加全自动实机验收（双架构 `lipo`/`otool -L`、`minos 11.0` 断言、`codesign` 严格校验、`SC_Updater` / `Pics_Updater` 实测、模拟安装/卸载端到端校验）。
- **正式发布 v1.2（双平台）**：
  - 将通过全部自动化验收的 `YGOPro-HTmod-macOS-Universal_1_2.zip`（40.37 MB）补充上传至 GitHub Release `1.2`（与 `YGOPro-HTmod-Setup_1_2.zip` 齐备）。
  - 同步更新 `README.md` 与 `docs/duel_preview_1_2.png`（`[skip ci]` 推送）。

## 当前云编译状态
- **Windows（Build Windows Only）**：Run `49803006943`（`e296cd90`）**通过（success）**。
- **macOS Universal**：Run `49817479097`（`ad9170d8`）**通过（success）**，双架构 `arm64 + x86_64`、`minos 11.0`、零非系统动态库依赖、全部自动化验收全绿。

## 未解决问题与下一步计划
- 待 GitHub `macos-15` ARM64 Runner 池恢复空闲后，可在需要时使用 `macos-15` 选项重编一次以同时产出原生 `arm64` 版 Python 更新器（目前游戏主程序已为原生 `arm64 + x86_64`，仅可选更新器在 M 芯片上通过 Rosetta 2 运行）。
- 收集 v1.2 发布后 Windows 与 macOS 玩家实机反馈，按需做细节微调。
