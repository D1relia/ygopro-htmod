# YGOPro-HTmod 上下文与更新记录

## v1.24 — 修复 MC 匹配进房时「决斗准备」弹窗错位裁剪 BUG

- **登记日期**：2026-12-23
- **提交记录**：`c890ce83` (`fix(ui): sync fadingList rects in OnResize and client size on Win32 init`)
- **修改文件**：`gframe/game.cpp`
- **云编译状态**：GitHub Actions `Build Windows Only` — Run `51365813003` **通过（success）**

### 1. 问题现象
玩家通过 MyCard（MC）匹配（以 `-j` 参数直接进房）进入房间后，`wHostPrepare`（「决斗准备」）外层窗口尺寸异常缩小至约 45%（保持 3:2 比例），但内部子控件（`→决斗者` 按钮、`[********]` 昵称框等）仍处于正常的新分辨率 `uiScale` 尺寸。

由于 Irrlicht 会按父窗口 `AbsoluteClippingRect` 裁剪子控件，右侧和下方的复选框、房间规则、`→观战者`/`准备`、卡组下拉框及`开始决斗`/`取消`按钮均被裁切隐藏且无法点击；而鼠标悬停时显示的玩家昵称（`setToolTipText`）由根 `IGUIEnvironment` 独立绘制，因此会完整飘在窗口框外。

### 2. 根本原因
1. **动画快照与 `OnResize()` 竞争覆写**：
   - `Game::ShowElement()` / `Game::HideElement()`（`gframe/drawing.cpp`）会在动画开始时将目标窗口当前的 `getRelativePosition()` 快照到 `FadingUnit::fadingSize`，并推入 `fadingList`（持续 10 帧）。
   - `Game::OnResize()`（`gframe/game.cpp`）在窗口尺寸变化时会调用 `ScaleGuiChildren()` 缩放子控件并重设父窗口尺寸，但此前**未同步更新 `fadingList` 中进行中条目的 `fadingSize` 与动画状态**。
   - 随后 `Game::DrawGUI()`（`gframe/drawing.cpp`）在 `fadingFrame` 归零时执行 `fu.guiFading->setRelativePosition(fu.fadingSize)`，将外层窗口永久覆写回 Resize 前的旧小尺寸。
2. **MC 匹配（`-j`）放大触发窗口期**：
   - `Game::Initialize()` 在进入 `MainLoop()` 处理 Windows 消息队列（`WM_SIZE` 等）前就执行了首次 `OnResize()`。
   - `gframe/gframe.cpp` 在 `STARTUP_JOIN_HOST` 分支于首帧前启动异步网络线程；服务器迅速返回 `STOC_JOIN_GAME` 触发 `ShowElement(wHostPrepare)`，将旧小尺寸写入 `fadingList`。
   - 紧接着 `MainLoop()` 首帧检测到窗口客户区尺寸变化触发二次 `OnResize()`，恰好撞上 `wHostPrepare` 仍在 `fadingList` 的 10 帧动画窗口期内。

### 3. 修复方案
1. **`Game::OnResize()` 同步 `fadingList`（`gframe/game.cpp`）**：
   - 在重设各窗口矩形前，若 `!fadingList.empty()`，用 `preResizeFadingRects` 快照记录每个非空 `fu.guiFading` 的原始 `getRelativePosition()`。
   - 在所有窗口及子布局重设完成后遍历 `fadingList`：仅对矩形发生变化（`updatedRect != it->second`）或已展开完成等待自动隐藏（`fu.fadingFrame == 0`），且宽高均为正值的条目，同步更新 `fadingSize`、`fadingUL`、`fadingLR` 与 `fadingDiff`。
   - 若 `fu.fadingFrame > 0`，将其置为 `1`，使紧接着的下一帧 `DrawGUI()` 走标准收尾逻辑：
     - **淡入（`isFadein == true`）**：精确定位到新 `fadingSize`、设为可见、恢复图标绘制并聚焦，保留 `autoFadeoutFrame`（如 `wACMessage`）。
     - **淡出（`isFadein == false`）**：设为隐藏并对齐新尺寸，安全保留 `signalAction` 在 `DrawGUI()` 中触发 `DuelClient::SendResponse()`。
     - **未参与 `OnResize()` 的弹窗**（如 `wBigCard`）：因矩形未变化且保护了正宽高判定，不会被误写中间态。
2. **`Game::Initialize()` Windows 窗口模式提前同步客户区尺寸（`gframe/game.cpp`）**：
   - 在 `SetWindowPos(...)` 之后调用 `GetClientRect(hWnd, &clientRc)`，当客户区宽高与 `driver->getScreenSize()` 不一致时立即调用 `driver->OnResize(...)`，消除进入 `MainLoop()` 首帧时的多余二次 `OnResize()`。

### 4. 相关代码索引
- `gframe/game.cpp`：`Game::Initialize()`（约 326–333 行）、`Game::OnResize()`（约 3479–3485、3719–3734 行）
- `gframe/drawing.cpp`：`Game::DrawGUI()` 动画收尾逻辑（约 1905–1955 行）、`Game::ShowElement()` / `Game::HideElement()`（约 2296–2353 行）
- `gframe/gframe.cpp`：`STARTUP_JOIN_HOST`（`-j` 启动流程，约 229–232 行）
- `gframe/duelclient.cpp`：`STOC_JOIN_GAME` 进房显示 `wHostPrepare`（约 670 行）、`setToolTipText` 独立提示文本（约 1046–1050 行）

### 5. 验证要点
- 通过 MC 匹配（`-j` 参数）直接进房，在不同分辨率与 DPI 缩放环境下确认「决斗准备」窗口外框与所有子控件尺寸一致、无裁剪。
- 窗口缩放/切换分辨率预设期间打开或关闭任意弹窗（如 `wHostPrepare`、`wOptions`、`wACMessage`、`wQuery`、`wCardSelect`），确认无错位、不卡动画、自动隐藏与网络响应正常。
