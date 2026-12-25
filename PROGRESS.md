# 开发进度交接（PROGRESS）

更新时间：2026-12-25 23:38

## 本次已完成（店里 PC：`v0.2.3 → v0.2.7`）
- **`v0.2.3` 正式签发上线**（`e9048871`，Build `51786778441`，Publish `51787939078`）：将家里 PC 的 NSIS 权限前置校验、`cards.zip` 四级离线兜底、决斗页视口锁定、卡组记忆、全月 D.P. 分页走势、`D.P.` 文案与赛后联动动效正式打包并签名上线。
- **`v0.2.4` 登录态保持 + 配置/数据目录同安装目录**（`3ae1d28f`，Build `51801295066`，Publish `51802458020`）：
  - `lib.rs` `mycard_restore_session_cmd` 优先返回内存 `state.mycard_session`，`App.tsx` 使用 `display: contents / none` 保持 `PlayPage` 常驻挂载，切换左侧标签不再重登钥匙串或重载数据；
  - `config.rs` 在 Windows 下安装目录可写时（排除 Cargo `deps` 测试目录），自动以安装目录作为 `bootstrap_dir()`，`launcher_config.json` 与 `versions/ resources/ overlays/ userdata/ logs/` 放在一起；老用户升级自动迁移配置文件并保留原 `data_root`；macOS 仍维持 `~/Library/Application Support/HTmod` 保护 `.app` 签名。
- **`v0.2.5`「卡组与录像」重构**（`5d314e93`，Build `51803127101`，Publish `51804330856`）：
  - 改为视口锁定双栏（`dr-root` / `dr-split` / `dr-panel` / `dr-scroll`）；
  - 左侧「本地卡组」新增 **卡组分类 → 卡组名** 联动筛选；
  - 后端 `decks_replays.rs` / `lib.rs` 新增带路径穿越与后缀校验的批量删除命令 `delete_local_decks_cmd` / `delete_local_replays_cmd`。
- **`v0.2.6` 修复「卡组与录像」底边截断**（`c5d42468`，Build `51804982475`，Publish `51806216914`）：
  - `PlayPage.tsx` 在 `subTab === "arena" || subTab === "decks"` 时挂上 `play-page--fit`；
  - `components.css` 给 `.dr-split` 补齐 `grid-template-rows: minmax(0, 1fr); align-items: stretch;`，给 `.dr-panel` 补齐 `height: 100%`（窄屏 `< 960px` 重置为 `auto`）；已实机截图验收通过！
- **`v0.2.7`「多选」升级为「管理」+ 卡组分类完整管理**（`4022aff4`）：
  - 左右两侧按钮统一改为 **`管理`** / **`退出管理`**；
  - 新增 `list_deck_categories_cmd` / `create_deck_category_cmd` / `rename_deck_category_cmd` / `delete_deck_category_cmd` / `move_decks_to_category_cmd`；
  - 卡组管理模式支持勾选卡组一键 **移动到分类**（自动处理重名）以及 **`管理分类`** 弹窗（新建、重命名、删除分类并将卡组安全移回「未分类」）。

## 当前云编译与线上发布状态
- **线上 GitHub Release `1.24 (Latest)`**：当前为已签名 **`v0.2.6`**（`htmod-1.24-c5d42468`）。
- **`v0.2.7`（`4022aff4`）**：纯 Windows 构建 `release-standalone.yml` Run [`51808172935`](https://github.com/D1relia/ygopro-htmod/actions/runs/51808172935) 正在后台运行中，完成后若仍未签发，只需触发 `publish-update-bundle.yml`（`run_id=51808172935`, `release_tag=1.24`）并在店里（有私钥的机器）运行 `.\scripts\sign-release.ps1 -ReleaseTag 1.24` 即可。

## 回家后待办
1. 确认 `v0.2.7` 构建 `51808172935` 已成功（及是否已完成发布签发）；
2. 实机验收 `v0.2.7`「卡组与录像」的 **`管理`** 模式（移动卡组到分类、新建/重命名/删除分类、多选删除卡组与录像）；
3. 继续按需打磨「卡组与录像」后续体验（或回到「社区大厅」做视觉/交互统一）；
4. 若需在非高峰时段补跑 macOS Universal DMG，可单独触发 `release-standalone.yml`（`target_platform=macos`）。
