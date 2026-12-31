# 开发进度交接（PROGRESS）

更新时间：2026-12-31

## 当前版本：HTmod `v1.25.1` / 独立启动器 `v1.0.0`
- 已同步上游萌卡 `1.036.2-21` / `Fluorohydride/ygopro` 至 `56eb9559` 与 KoishiPro `Tsunagite` 有效修复，详细变更见 [HTMOD_CONTEXT.md](HTMOD_CONTEXT.md)：
  - **内核消息缓冲安全修复**（`ef9071f8`）：`single_mode.cpp` / `replay_mode.cpp` / `replay_mode.h` 调用 `get_message_length()` 动态扩容并安全处理重启失败；
  - **KoishiPro 自动观战清理修复**（`01b54869`）：`replay_mode.cpp` 保持渲染循环存活至 `EndDuel()` 清理完成后再关闭窗口；
  - **数据与子模块同步**：`lflist.conf` 更新 `2027.1` OCG 禁卡表、`strings.conf` 新增 `0x10c5`、`ocgcore` 指针更新至 `purerosefallen/ygopro-core` `6ed1c2fa`；
  - **CI 清理**：删除未使用的上游残留 `.github/workflows/build.yml`。

## 构建与发布状态
- 正在验证 **Windows + macOS Universal** 云编译与 `release-standalone.yml` 合包（`release_version=1.25.1`），通过后发布至 GitHub Release **`1.25.1`（`Update 1.25.1`）**，最终由本地执行离线签名（`.\scripts\sign-release.ps1 -ReleaseTag 1.25.1`）。
