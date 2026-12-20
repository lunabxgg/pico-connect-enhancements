<img src="docs/images/logo.png" width="88" align="right" alt="logo">

# PICO 手势与手腕追踪增强

**Wrist Tracker & Optical Hand Fusion Edition for PICO Connect / SteamVR / VRChat**

专为 **「PICO 体感追踪器（绑手腕开启全身追踪）+ PICO 裸手视觉手势追踪」** 玩家打造的社区增强分支。彻底解决裸手玩 VRChat 时手移出头显视野（垂放身侧、贴近胸前、背到身后或转头）就卡在半空、视野边缘乱跳、手腕折角扭曲、缺少双手侧键，以及裸手无法摆 T 姿势校准全身、无法呼出 OVR 工具的痛点。

> **项目声明与致谢**
> - 本项目是基于 [`doxtor6/pico-connect-enhancements`](https://github.com/doxtor6/pico-connect-enhancements)（v1.6.0）扩展开发的开源社区分支，遵循 [MIT 许可](LICENSE) 发布。感谢原作者 `doxtor6` 构建的优秀驱动代理框架、手势防抖与事务式安装器。
> - 非官方社区工具，与 PICO / 字节跳动无关，仓库与安装包均**不包含**任何 PICO 官方原始二进制文件。安装前会在本机自动校验并备份原文件，随时可一键卸载并原样恢复。

---

## ✨ 核心亮点

- 🎯 **视野中心到边缘平滑梯度融合（95% → 10% → 0%）**：实时感知头显视线朝向，手在眼睛正前方采用 **95% 视觉定位 + 5% 动捕**精准跟手；手移向视野外围时视觉权重自动平滑降至 **10%**（90% 动捕主导），自动屏蔽边缘模糊假帧；移出视野无缝切入 **100% 动捕接管**，重新举到眼前柔和过渡，全程零跳变、不卡手。
- 🖐️ **小臂自然平直延伸 & 保持脱视前指型防反折**：实时对齐手肘与手腕小臂方向，手垂放身侧脱离视线时，手腕骨与手掌顺着小臂自然平直延伸；手指稳稳保持脱视前的自然弯曲角度，并带实时生理防反折锁，杜绝指节向手背外翻。
- ⚖️ **双手对称侧键 Grip 与同步捏合防偏移**：左右手均支持侧键 Grip 抓取（关闭「抓取时要求食指参与」时，左右手均只需后三指弯曲即可触发侧键），且左右手同步启用 One Euro 自适应防抖与**捏合点击防偏移**，手感一致不割裂。
- 🧍 **VR 眼前悬浮弹窗延时全身校准（默认 10 秒，双缓冲无闪烁）**：**左手四指全握拳 3 次**，VR 视野中央瞬间弹出 **4 秒确认提示框**；再左手握拳 1 次即进入 **10 秒倒计时**（面板支持 2–15 秒调节），留足时间从容张开双臂摆好标准 T 姿势，倒计时结束自动同时按下左右双扳机完成 VRChat 全身校准。
- 🖥️ **无手柄联动 OVR Toolkit 与 OVRAS 空间拖拽**：
  - **右手四指全握拳 3 次（3 秒内）** → 自动发送双手 Grip 快速双击，随时呼出或隐藏 **OVR Toolkit** 窗口（不受「要求食指参与」开关影响）。
  - **左手大拇指 + 小指指尖接触并上下移动** → 按住左控制器 `Y` 键，直接驱动 **OVR Advanced Settings** 空间高度拉高与拉低，避免左手握拳误触；**2 秒内连碰 3 次**自动发送左 `Y` 键快速双击，一键重置空间高度。
- ⚙️ **全功能独立通用开关，1 秒实时热更新**：所有融合参数与快捷手势均可在控制面板独立启停（未佩戴追踪器或未安装 OVRAS 的玩家也可按需开关），无需重启 SteamVR。同时完整保留原版 **VRChat 射线交互修复、桌面串流码率调节、一键卸载还原与 PICO 互联更新后一键修复**。

| 手腕追踪融合（上半部） | VRChat / OVR 快捷手势（下半部） |
|---|---|
| ![手腕追踪融合](docs/images/panel-wrist-fusion.png) | ![快捷手势增强](docs/images/panel-wrist-shortcuts.png) |

| VR 眼前全身校准确认框 | VR 眼前全身校准倒计时（无闪烁） |
|---|---|
| ![校准确认框](docs/images/calib-hud-confirm.png) | ![校准倒计时](docs/images/calib-hud-countdown.png) |

---

## 📖 简易使用手册

### 第一步：穿戴与软件准备

1. **穿戴追踪器**：佩戴好 PICO 体感追踪器（其中两个绑在左右手腕，用于提供全身与手腕追踪点位），在头显内完成追踪器校准。
2. **开启手势追踪（必做）**：在电脑端打开 **PICO 互联（PICO Connect）**，确保已开启 **手势追踪** 与全身追踪连接。没有开启手势追踪时，头显不会向电脑上报裸手骨骼数据。

---

### 第二步：一键安装、卸载与更新后修复（约 1 分钟）

1. 在右侧 **[Releases](../../releases/latest)** 下载单文件安装包 `PicoEnhancements.exe` 并双击运行（若弹出 Windows SmartScreen 提示，点击 **更多信息 → 仍要运行**）。
2. 跟随 **4 步安装向导** 完成安装：
   - **① 找到 PICO 互联**：自动识别本机 `PICO Connect` / `PICO Connect TMP` 目录。
   - **② 退出相关程序**：确保 PICO 互联（需从右下角托盘退出）、SteamVR、VRChat 已关闭，也可直接点击向导中的 **「帮我关闭」**。
   - **③ 安装增强**：点击 **「安装」** 并在管理员权限弹窗点“是”，程序会自动备份原文件并写入增强模块。
   - **④ 开始使用**：依次启动 PICO 互联与 SteamVR，放下实体手柄、抬起双手即可生效！桌面会生成 **「PICO 增强控制面板」** 快捷方式，随时打开调参。

> **卸载与更新后修复（完整保留原版安全机制）**
> - **卸载恢复原版**：打开控制面板左下角 **「安装管理…」 → 「卸载并恢复原版」**，或在 Windows「已安装的应用」中卸载，即可用本机备份将 PICO 互联完整还原。
> - **PICO 互联更新后修复**：PICO 互联官方更新会覆盖驱动文件。更新后如果手势或手腕融合失效，重新打开 `PicoEnhancements.exe`（或控制面板 → 安装管理…）点一次 **「修复 / 重新安装」** 即可恢复，原有设置会自动保留。

![安装向导](docs/images/setup-wizard.png)

---

### 第三步：裸手操作与快捷手势速查表

| 手别 | 手势动作 | 触发效果 | 适用场景 |
|---|---|---|---|
| **右手** | 拇指 + 食指轻捏 | **右扳机（点击 / 拖拽）** | VRChat 菜单点击、UI 交互（自带防偏移） |
| **右手** | 手指弯曲（支持四指或仅后三指） | **右 Grip 侧键（抓取）** | 抓取物品、表情手势 |
| **右手** | **3 秒内四指全握拳 3 次** | **呼出 / 隐藏 OVR Toolkit** | 免手柄随时开关 OVR 桌面悬浮窗（独立于食指开关） |
| **左手** | 掌心朝上 + 拇指食指捏合 1 秒 | **打开 / 关闭 SteamVR 菜单** | 呼出 SteamVR Dashboard（已同步开启防偏移） |
| **左手** | 手指弯曲（支持四指或仅后三指） | **左 Grip 侧键（抓取）** | 左手抓取物品、对称手势交互 |
| **左手** | **3 秒内四指全握拳 3 次 → 4 秒内再握 1 次** | **VR 眼前弹窗 10 秒倒计时 → 自动齐按双扳机** | **VRChat 裸手全身追踪 T 姿势延时校准** |
| **左手** | **大拇指 + 小指接触并上下移动** | **按住左控制器 `Y` 键** | **OVR Advanced Settings 空间高度拉高 / 拉低** |
| **左手** | **大拇指 + 小指 2 秒内连碰 3 次** | **自动发送左 `Y` 键快速双击** | **OVR Advanced Settings 一键重置空间高度** |

---

### 第四步：VRChat 与 OVR 软件配合技巧

1. **VRChat 裸手全身追踪延时校准**：
   - 在 VRChat 快捷菜单点击进入全身校准（白球模型状态）。
   - **左手四指全握拳 3 次**，眼前瞬间弹出 4 秒确认悬浮框；在 4 秒内**左手再握拳 1 次**确认（不握拳 4 秒后自动消失防误触）。
   - 确认后眼前显示 **10 秒倒计时**（可在控制面板调整为 2–15 秒），从容张开双臂摆好标准 T 姿势，倒计时结束自动同时按下左右双扳机完成校准！
2. **OVR Toolkit 窗口开关**：
   - OVR Toolkit 默认使用“快速双击双手 Grip”切换窗口编辑模式。只要在头显视野内用 **右手四指全握拳 3 次**，即可一键呼出 OVR 窗口；再握拳 3 次即可隐藏（即使你在面板里关闭了「抓取时要求食指参与」也依然稳定生效）。
3. **OVR Advanced Settings（OVRAS）高度拖拽与重置**：
   - 在 SteamVR 的 OVRAS → `Bindings（按键绑定）` → `Motion` 中，为左控制器的 **`Y` 键**分别添加两个独立的「当作按钮使用」项：第一项单击绑定 **Left Hand Space Drag**，第二项双击绑定 **Reset Offsets**（注意不要把单击和双击合在同一个按钮块里，否则按住拖拽会失效）。
   - 使用时，**左手大拇指与小指指尖相触按住**即可上下拖拽空间高度（自动抑制左 Grip 防误抓）；**2 秒内轻触 3 次**即可自动触发双击一键复位。
   - *注：如果你没有安装 OVRAS，可在控制面板关闭「左手拇指 + 小指接触 → OVRAS 空间高度拖拽」，避免触碰游戏内的 Y 键功能。*
4. **手腕绑带角度微调**：
   - 不同玩家手腕绑带的佩戴朝向可能略有差异。如果双手自然垂在身侧（视线外）时觉得镜子里的手心偏前或偏后，打开控制面板调整 **「左 / 右手视野外手掌旋转微调」**（每次 ±15°~30° 试一下），约 1 秒即可在镜子里实时看到效果。

---

## 🛠️ 控制面板其他功能页

除新增的 **「手腕追踪融合」** 专页外，本版本完整包含以下三页增强功能：

| 手势与射线 | 整手防抖 | 桌面串流 |
|---|---|---|
| ![手势与射线](docs/images/panel-gestures.png) | ![整手防抖](docs/images/panel-smoothing.png) | ![桌面串流](docs/images/panel-desktop.png) |

- **手势与射线**：自定义左手呼出 SteamVR 菜单的保持时长与掌心倾角、**左右手对称侧键 Grip**、**左右手同步捏合点击防偏移**、模拟手柄射线俯仰下倾角，并屏蔽 PICO 原生易误触的系统手势。附带 VRChat 裸手射线交互补丁。
- **整手防抖**：基于 One Euro 自适应滤波同步平滑左右手位置与旋转，静止不抖、快速挥手不拖影。
- **桌面串流**：自定义 PICO 互联“电脑桌面”目标视频码率（5–300 Mbps，不影响 VR 游戏串流本身的设置）。

---

## 💻 兼容性

- **系统要求**：Windows 10 / 11 64 位、SteamVR、PICO 互联（PICO Connect）。
- **版本兼容**：已在 **PICO 互联 20.6.7**（串流服务 2.5.6.7）完整验证；其他新版 PICO 互联会自动通过 PE 结构特征以**兼容模式**安装。无法识别的非 PICO 文件会自动拒绝修改，确保安全。

---

## 🔧 从源码构建

本分支构建脚本同时支持 **Visual Studio 2022 C++ Build Tools (`cl.exe`)** 与 **MinGW-w64 (`g++.exe`)**，配合 Windows 自带的 `.NET Framework 4.x` (`csc.exe`) 即可一键编译打包：

```powershell
# 自动检测本机 MinGW-w64 g++ 或 Visual Studio 2022 x64 MSVC (cl.exe)
powershell -NoProfile -ExecutionPolicy Bypass -File .\Build-All.ps1
```

构建脚本会依次编译并运行 `hand/`（手势与手腕融合驱动代理 + 单元测试）和 `sdk/`（桌面串流码率代理 + 协议测试），最后打包生成 `app\build\PicoEnhancements.exe`，全程不会修改系统目录。

如需在本机运行完整隔离安装与界面渲染自检：

```powershell
Start-Process -Wait -NoNewWindow .\app\build\PicoEnhancements.exe -ArgumentList '--self-test', '"<原版 driver_pico.dll>"', '"<原版 ps_pico_connect_external_sdk.dll>"', '"<测试输出目录>"'
```

---

## 📄 开源许可与致谢

- 源码遵循 **[MIT License](LICENSE)** 开源。
- 上游项目：[**doxtor6/pico-connect-enhancements**](https://github.com/doxtor6/pico-connect-enhancements) —— 感谢 `doxtor6` 的原始架构与开源贡献。
- 第三方声明：包含 Valve OpenVR 驱动接口头文件（BSD-3-Clause，见 `hand/OPENVR-LICENSE.txt` 及 `app/licenses/`）。PICO 与 PICO 互联为各自权利人的商标。

---

## 🌐 English Summary

**PICO Connect Enhancements — Wrist Tracker & Optical Hand Fusion Fork** (Unofficial community fork of [`doxtor6/pico-connect-enhancements`](https://github.com/doxtor6/pico-connect-enhancements), MIT Licensed).

Designed for VRChat / SteamVR players who wear **PICO Motion Trackers on their wrists** while using **PICO Connect Optical Hand Tracking**:
- **HMD FOV-Gradient Wrist + Optical Fusion (95% → 10% → 0%):** Uses up to 95% optical precision dead-center in front of the eyes, smoothly fades to 10% optical / 90% motion-tracker in the periphery (with an outlier glitch guard), and seamlessly hands over to 100% wrist tracking out of FOV with silky re-entry blending.
- **Forearm-Parallel Out-of-FOV Standby & Anti-Flip Finger Hold:** Aligns the true wrist-to-middle-knuckle bone axis collinearly with the live `Elbow → Wrist` forearm vector when out of sight, holds the clean pre-loss finger pose steady without sudden popping, and clamps anatomical hyper-extension in real time.
- **Symmetrical Both-Hand Grip & Stabilization:** Both Left and Right hands support Grip (including 3-finger mode when "Require Index Finger" is off) alongside One Euro smoothing and pinch click-drift stabilization.
- **Controller-Free VRChat / OVR Gesture Macros (Individually Toggleable):**
  - **Right 4-finger fist 3× (within 3s):** Double-taps Left+Right Grip to toggle **OVR Toolkit** (independent of the index-finger grip setting).
  - **Left 4-finger fist 3× (within 3s):** Pops up a flicker-free, double-buffered VR HUD confirmation card (4s); clenching once more starts a 10s (configurable 2–15s) countdown and pulses Left+Right Triggers simultaneously to confirm **VRChat FBT calibration**.
  - **Left thumb + pinky contact:** Holds Left `Y` (`/input/y/click`) for **OVR Advanced Settings** Space Drag; tapping 3× within 2s sends a crisp Left `Y` double-tap to reset space offsets.
- Retains full one-click uninstall (restoring backed-up PICO originals) and one-click repair after PICO Connect updates. Builds out-of-the-box with `Build-All.ps1` using Visual Studio 2022 Build Tools (`cl.exe`) or MinGW-w64 (`g++.exe`).
