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

---

## 1.23 Modern UI 视觉与阵营用色规范（终版）

> 适用范围：仅约束 `gameConf.modern_ui == true` 分支下的 UI 控件、HUD、面板、飘字与 3D 决斗特效。
> 核心原则：**单色相制**——己方全局唯一基准蓝 `#38BDF8`，对手全局唯一基准红 `#FB5A68`；严禁派生次级浅粉边（如 `#FF7A86`）或暗灰红边（如 `#D85E6C`），所有边框与控件层级**仅靠 Alpha 通道区分**。

### 1. 阵营核心色表
| 阵营 | 用途层级 | Hex | RGB | 适用部位 |
| :--- | :--- | :--- | :--- | :--- |
| **己方 · 冰青蓝** | **唯一主色（边框 / 图标 / 文字 / 连锁）** | `#38BDF8` | `56, 189, 248` | 己方 HUD 外框、LP 进度条与数字、回合指示、全部层级连锁环、左侧面板图标/外框/角标/溢出格 |
| **己方 · 冰青蓝** | **浅色角标字** | `#E0F4FF` | `224, 244, 255` | 己方非零计数角标数字（`badgeFg`） |
| **对手 · 亮绯赤** | **唯一主色（边框 / 图标 / 警示 / 连锁）** | `#FB5A68` | `251, 90, 104` | 对手 HUD 外框、LP 进度条与数字、弹窗顶条与外框、攻击/投降/退出/关闭悬停细边、伤害/支付飘字（`0xfffb5a68`）、攻守下降红字、全部层级连锁环、左侧面板图标/外框/角标/标签/溢出格、3D 区域指示线 |
| **对手 · 亮绯赤** | **浅色柔字 / 角标字** | `#FFE0E5` | `255, 224, 229` | 暗红底上的浅粉白辅助字与计数角标数字（`badgeFg`；主文字保持纯白） |
| **对手 · 暗绯底** | **常态暗底（L1）** | `#321620` | `50, 22, 32` | 攻击/投降/退出/删除按钮常态底、左侧「已展示 → 对手」标签、计数角标填充（`A=235`）、溢出格暗底 |
| **对手 · 暗绯底** | **悬停 / 激活 / 强调底（L2）** | `#541F2E` | `84, 31, 46` | 按钮悬停底、右上角「对手」切换键、弹窗「投降」徽章、叠放/卡表对手浮窗（`0xe6541f2e`）、抽屉对手分组标题 |
| **通用功能色** | **回复 / 正向增益** | `#34D399` | `52, 211, 153` | `MSG_RECOVER` 飘字、己方超额 LP 进度条 |

### 2. 外框与层级 Alpha 规范（深蓝底 `#131D2F` 混色校准）
| 外框层级 | 己方 `SColor(A, R, G, B)` | 对手 `SColor(A, R, G, B)` | 适用部位 |
| :--- | :--- | :--- | :--- |
| **L1 核心高亮** | `(255, 56, 189, 248)` | `(255, 251, 90, 104)` | 顶栏 HUD 外框、主按钮（攻击/投降确认）、弹窗外框、关闭悬停、左侧图标、切换键、连锁环 |
| **L2 危险按钮叠加边** | — | `(215, 251, 90, 104)` | 左上角常驻 `btnLeaveGame`（投降）/ `btnReplayExit`（退出） |
| **L3 角标 / 标签边框** | `(235 → 255, 56, 189, 248)` | `(235 → 255, 251, 90, 104)` | 左侧计数角标（常态 → 高亮）、「已展示 → 对手」标签 |
| **L4 信息面板区域大框** | `(200, 56, 189, 248)` | `(220, 251, 90, 104)` | 左侧「表侧额外 / 除外 / 墓地」外框、`+N张 查看` 溢出格边框（对手 `A+20` 补偿冷底衰减） |
| **L5 次级分割线 / 弱框** | `(140 ~ 180, 56, 189, 248)` | `(150 ~ 185, 251, 90, 104)` | 区域抽屉内部分割线、非焦点弱边框 |

### 3. 3D 特效例外、飘字与白名单
- **3D 攻击引导线与菱形脉冲（`DrawAttackEffects()` 例外保留发光色阶）**：
  - 己方：衬底 `12, 48, 74` / 主光 `56, 189, 248` / 过渡 `186, 230, 253` / 亮芯 `240, 249, 255`
  - 对手：衬底 `84, 24, 38` / 主光 `251, 90, 104` / 过渡 `255, 152, 162` / 亮芯 `255, 241, 243`
- **LP 变动飘字**：字号 1:1 复用顶部 `lpcFont`；无描边单遍净字 + 正下方单层极细投影（偏移 `1.6 × yScale`，`RGBA(4, 8, 16, 180)`），禁用描边与多层暗晕。
- **3D 牌桌贴图**：`htmod_textures/` 下 5 张牌桌贴图保留原版柔雾暗底，不跟随前景 UI 提亮。
- **不可覆盖白名单**：非 `modern_ui` 原版经典分支、通用聊天颜色表、卡牌种类/属性固有色（陷阱洋红/超量紫等）、琥珀金/黄色语义（计时警告/超额 LP/发动按钮/已展示高亮）。
