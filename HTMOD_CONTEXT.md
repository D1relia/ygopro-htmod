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

## v1.23 Modern UI 视觉与阵营用色规范（终版）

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

## v1.23 攻击动作重制规范

> **Agent 交接铁律**：以下所有实现仅作用于 `modern_ui` 分支，**严禁改动非 `modern_ui` 原版经典分支**。所有帧数、坐标偏移、色阶与动画曲线均已完成多轮实机录像验收，后续迭代不得擅自回滚或“顺手优化”。

---

### 1. 视觉基线与配色锁死
- **严格单色相制**：
  - 己方唯一主色：冰青蓝 **`#38BDF8`**（`RGB(56, 189, 248)`），高光过渡 `#BAE6FD` / `#F0F9FF`，深蓝衬底 `RGB(12, 48, 74)` / `RGB(6, 20, 38)`。
  - 对手 / 战伤 / 攻击警示唯一主色：亮绯赤 **`#FB5A68`**（`RGB(251, 90, 104)`）。
  - 暗红功能面两档锁定：常态 **`#321620`**、悬停/激活 **`#541F2E`**。
- **美学准则**：现代竞技客户端（Master Duel 方向）克制观感，零臃肿粒子、零缩放呼吸动画。
- **坐标系方向**：己方（`controler == 0`）朝向对手为 **`dirY = -1.0f`**，对手（`controler == 1`）朝向己方为 **`dirY = +1.0f`**。

---

### 2. 五段式攻击动作与双模式帧数（60fps 基准）
- **涉及文件**：
  - `gframe/duelclient.cpp`：`MSG_ATTACK` 攻击参数初始化（约 L3932–3982）与同步等待循环（约 L3991–3999）。
  - `gframe/game.cpp`：`atk_motion_frame` 每帧插值更新循环（约 L6500–6570）。
- **双模式精确帧数（`isHeavy = (aatk >= 3000)`）**：

| 阶段 | 变量 | 加快动画 (`quick = true`) | 正常模式 (`quick = false`) | 职责与表现 |
| :--- | :--- | :--- | :--- | :--- |
| **Phase 1 起势后撤** | `fLift` (`atk_f_lift`) | **`9`** | **`11`** | 抬升浮空 + 明显反方向拉弓蓄力 |
| **Phase 2 顶点悬停** | `fHold` (`atk_f_hold`) | 普通 **`3`** / 重击 **`4`** | 普通 **`4`** / 重击 **`5`** | 蓄力顶点短暂定格 |
| **Phase 3 爆发俯冲** | `fLunge` (`atk_f_lunge`) | **`8`** | **`9`** | 纯单段 `easeInCubic(t)` 爆发突击与残影展开 |
| **Phase 4 撞击顿帧** | `fHit` (`atk_f_hit`) | 普通 **`5`** / 重击 **`6`** | 普通 **`6`** / 重击 **`7`** | 撞击点微停 + 闪白 + 震屏 + 菱形脉冲 |
| **Phase 5 缓动回位** | `fReturn` (`atk_f_return`) | **`11`** | **`12`** | `EaseInOutCubic` 顺滑回位 |
| **总帧数（时长）** | `totalFrames` | **普通 `36`（0.60s）/ 重击 `38`（0.63s）** | **普通 `42`（0.70s）/ 重击 `44`（0.73s）** | `WaitFrameSignal(1)` 自动同步 |

- **等待帧同步机制（`duelclient.cpp`）**：使用 `guard = totalFrames * 2 + 24` 兜底上限并逐帧轮询 `!atk_motion_active`，改帧数自动同步、不截断。
- **轨迹与姿态参数**：
  - **Phase 1 蓄力顶点**：`atk_windup_pos = startPos - dir * (isHeavy ? 0.40f : 0.34f) + irr::core::vector3df(0.0f, 0.0f, isHeavy ? 1.12f : 0.95f)`；俯仰角 `curRot.X` 随 `easeOutCubic` 抬至 `pitchSign * 0.22f`，同步叠加偏转角 `atk_yaw_delta`。
  - **Phase 2 顶点微抬**：`apexPos` 高度额外 `+0.06f`（总计 `+1.01f / +1.18f`），俯仰角定格在 `pitchSign * 0.24f`。
  - **Phase 3 俯冲落点**：`atk_lunge_pos = startPos + dir * stopDist + irr::core::vector3df(0.0f, 0.0f, 0.42f)`；纯单段 `easeInCubic(t)` 由 `apexPos` 直冲至 `atk_lunge_pos`。
  - **Phase 4 重击差异化**：`ATK >= 3000` 撞击瞬间触发双层菱形回波脉冲，且 `fHold` 与 `fHit` 各多 1 帧。
  - **气泡保留规则**：攻击俯冲期间**禁止隐藏**攻守气泡与等级/阶级/Link 角标（防止加速动画下闪烁鬼畜）。

---

### 3. 直攻四点同步锚点、3D 引导线与战伤飘字
- **直攻落点统一锚定**：对齐受击方魔陷区中格（索引 `2`）外底边正中（`Y = ±3.2f`），四处严格联动零穿模：
  1. 3D 攻击引导线终点；
  2. 撞击菱形脉冲中心；
  3. 攻击卡面俯冲停靠与回弹（底边回退 `0.40f`，绝不穿入对方手牌）；
  4. 直攻 LP 战伤飘字锚点。
- **3D 攻击引导线（`gframe/drawing.cpp` → `DrawAttackEffects()`）**：
  - 四层发光材质管线（`GetAttackBackMaterial` / `GetAttackGlowMaterial`）：深海蓝衬底 `RGB(12, 48, 74)` → `#38BDF8` 外晕 → `#BAE6FD` 过渡带 → `#F0F9FF` 高亮能量芯。
- **LP 战伤飘字（`gframe/drawing.cpp` → `lpcstring`）**：
  - 样式：无描边单遍净字 `#FB5A68` + 极细贴边影（`1.6 * yScale`）。
  - 垂直偏移：
    - **非直攻怪兽战伤**：`liftPx = 46.0f * yScale`（起跳底边彻底脱离攻守气泡上沿）。
    - **直攻（`lpc_is_direct`）**：对手受击 **`-34.0f * yScale`**（压在对方手牌下方），我方受击 **`+24.0f * yScale`**。

---

### 4. 可攻击指示器：3D「上窄下宽」清透折光导光双翼
- **调用位置**：`gframe/game.cpp` 的 **3D 牌桌渲染阶段**（卡牌之后、紧邻 `DrawAttackEffects()` 之前）调用 `DrawModernAttackReadyMarkers()`（实现位于 `gframe/drawing.cpp`）。使用当前 3D 相机投影/视图矩阵与单位世界矩阵，原生贴合棋盘俯视透视与 M1–M5 列向斜角，且不遮挡 2D 气泡与 `wCmdMenu`。
- **显示时机**：遍历 `dField.mzone[0/1]` 检查 `pcard->cmdFlag & COMMAND_ATTACK`，在 `atk_motion_active || is_attacking` 时立即跳过隐藏（点击攻击瞬间全员消失）。
- **几何规范（方案 1A 卡缘前探 · 流线锥形 · 零缩放）**：
  - 基准锚点：卡面上沿外缘正中 `baseX = curPos.X`, `baseY = curPos.Y + dirY * 0.50f`, `baseZ = curPos.Z + 0.045f`；**无中轴光针、无黑盾/胶囊底板、无卡周外框**。
  - **上翼（前锋翼，略窄）**：半宽 `0.135f`，纵向厚度 `0.056f`，外缘顶尖 `baseY + dirY * 0.180f`，外缘尾端 `baseY + dirY * 0.088f`（斜率 `0.68`）。
  - **下翼（推进翼，略宽）**：半宽 `0.172f`，纵向厚度 `0.058f`，外缘顶尖 `baseY + dirY * 0.055f`，外缘尾端 `baseY - dirY * 0.062f`（斜率 `0.68`，与上翼保持 `0.069f` 均匀负空间）。
  - **上飘回波（逸出细线）**：半宽 `0.135f`，厚度 `0.016f`，自 `baseY + dirY * 0.180f` 沿 `dirY` 按 `easeOutQuad` 前移 `0 → 0.095f`，色值 `#38BDF8`。
- **4 层清透折光玻璃材质（35% 中脊双斜面）**：
  1. **贴形浮空影**（`GetAttackBackMaterial(false)`，`RGB(6, 20, 38)`，偏移 `Z - 0.008f`、`baseY - dirY * 0.014f`、微扩 `+0.008f`）：Alpha `85 → 110`。
  2. **外围柔光晕**（`GetAttackGlowMaterial(false)`，`Z - 0.003f`、外扩 `+0.018f`、`#38BDF8`）：待机 Alpha `0.04 → 0.58`。
  3. **核心双斜面棱体**（`GetAttackBackMaterial(false)`，沿距外缘 `35%` 中脊分为前坡亮边与后坡 65% 饱满冰青玻璃，按 `lit ∈ [0, 1]` 线性插值）：
     - 外缘顶点：`RGB(32, 132, 198)` A `0.50` → `RGB(135, 228, 255)` A `0.96`
     - 35% 中脊顶点：`RGB(72, 178, 232)` A `0.58` → `RGB(245, 252, 255)` A `1.00`
     - 内缘顶点：`RGB(14, 78, 138)` A `0.36` → `RGB(48, 185, 248)` A `0.88`（下翼峰值乘 `0.92f` 凸显上翼聚能接力）
  4. **中脊高光晶丝**（`GetAttackGlowMaterial(false)`，宽 `0.24x` 贴合 35% 中脊，`RGB(240, 250, 255)`）：待机 Alpha `0.00 → 0.78`。
- **导光灯三拍流转动效**：
  - 周期 **`1.15s`**，格位错相 `phase = fmodf(t / 1.15f + pcard->sequence * 0.16f, 1.0f)`（若需多怪同频闪烁仅需将 `0.16f` 改为 `0.0f`）。
  - `chasePulse(phase, start, end)`：前 `22%` 按 `easeOutCubic` 瞬间通电，后 `78%` 按 `(1 - k)^2` 余晖缓落。
  - 三拍接力与休止：下翼 `[0.00, 0.44]` → 上翼 `[0.22, 0.68]` → 回波 `[0.32, 0.76]`（前 `18%` 拉起至 `0.58` 后二次淡出）→ `[0.76, 1.00]` 约 `0.28s` 暗蓝玻璃休止。
  - **悬停反馈**：保持 `1.15s` 周期不断相，轻浮 `Z + 0.025f`、微前探 `dirY * 0.028f`，亮度托底 `lit = 0.38f + 0.62f * lit`，外晕与中脊高光 Alpha 额外 `+0.14f`（上限 `1.0f`）。

---

### 5. 命令菜单与构建部署约束
- **`wCmdMenu` 攻击键按下态**：`btnAttack` 常态 `#321620`、悬停 `#541F2E`、按下态保持暗红体系 + `#FB5A68`（`A=255`）亮绯边框，**禁止按下瞬间回退默认亮蓝**。
- **Windows 云编译指令集锁死（`build-win.yml`）**：
  - `.github/workflows/build-win.yml:L349` 锁定使用 **`.\premake5.exe vs2022 --use-simd=sse2`**（提交 `83d66f55`），**严禁改回 `--use-simd=avx2`**（避免在 Intel 2/3 代酷睿如 i5-2520M 等老 CPU 上触发退出码 `3221225501` / `0xC000001D` 非法指令闪退，并防止 Opus 编译进 AVX2 路径）。
- **跨机部署路径**：`Build Windows Only` 产物统一替换至 `%APPDATA%\MyCardLibrary\ygopro\ygopro.exe`（自动兼容家里 `Pervin` 与店里 `pervi` 账号）。

---

### 6. 已踩坑与明确否决项（严禁回归）
- **禁止**把可攻击箭标退回 2D 屏幕层绘制（失去 3D 透视斜角，产生贴在玻璃上的割裂感）。
- **禁止**对宽双翼叠加多层高强度加法材质（RGB 溢出烧成纯白死块）或收细至 `0.038f` 以下（透视压缩后触发亚像素发虚发灰）。
- **禁止**给双翼加不透明深色盾形/胶囊底板（破坏清透悬浮观感）。
- **禁止**在 Phase 3 `fLunge` 前段拆分短促后撤（帧数少会导致 `quick_animation` 跳过或首帧瞬移），后撤蓄力必须留在 Phase 1 `atk_windup_pos`。
- **禁止**将待机波谷亮度抬至 `0.72+`（会压缩动态范围导致流转肉眼不可见）。