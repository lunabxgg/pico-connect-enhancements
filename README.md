<img src="docs/images/logo.png" width="88" align="right" alt="logo">

# PICO 手势与手腕追踪增强

**Wrist Tracker & Optical Hand Fusion Edition for PICO Connect / SteamVR / VRChat**

专为 **「PICO 体感追踪器（绑手腕开启全身追踪）+ PICO 裸手视觉手势追踪」** 玩家打造的社区增强分支。彻底解决裸手玩 VRChat 时手移出头显视野（垂放身侧、贴近胸前、背到身后或转头）就卡在半空、手掌翻转扭曲、裸手无法摆 T 姿势校准全身，以及缺少实体按键呼出 OVR 工具的痛点。

> **项目声明与致谢**
> - 本项目是基于 [`doxtor6/pico-connect-enhancements`](https://github.com/doxtor6/pico-connect-enhancements)（v1.6.0）扩展开发的开源社区分支，遵循 [MIT 许可](LICENSE) 发布。感谢原作者 `doxtor6` 构建的优秀驱动代理框架、手势防抖与事务式安装器。
> - 非官方社区工具，与 PICO / 字节跳动无关，仓库与安装包均**不包含**任何 PICO 官方原始二进制文件。安装前会在本机自动校验并备份原文件，随时可一键卸载并原样恢复。

---

## ✨ 核心亮点

- 🎯 **手腕追踪器 + 视觉手追无缝融合**：手在视野内时默认采用 **85% 视觉定位 + 15% 手腕追踪器**，既精准跟手又抑制惯性漂移；当手贴近胸前盲区、放到身后或转头脱离视野时，瞬间锁定空间偏移并由 SteamVR 手腕追踪点（`LeftWrist` / `RightWrist`）无缝接管移动，**零跳变、不卡手**。
- 🖐️ **自然垂手待机与五指防反折舒展**：手离开视线后平滑过渡至自然垂放身侧的手掌朝向（支持按个人绑带角度微调），自动压制视野边缘的手指外翻，并在 0.3 秒内舒展为自然伸直手型。
- 🧍 **VRChat 全身追踪 5 秒延时自动校准**：解决裸手模式下“右手点确认就必须抬手瞄准，没法张开双臂摆 T 姿势”的冲突——点开校准后，**右手拇指与食指捏住 1 秒**即启动 5 秒倒计时，从容摆好标准 T 姿势后驱动自动同时按下左右双扳机完成校准。
- 🖥️ **无手柄联动 OVR Toolkit 与 OVRAS 空间拖拽**：
  - **右手 3 秒内连续握拳 3 次** → 自动触发双手 Grip 快速双击，随时呼出或隐藏 **OVR Toolkit** 窗口。
  - **左手握拳上下移动** → 映射左控制器 `Y` 键，直接驱动 **OVR Advanced Settings** 空间高度拉高与拉低（双击握拳可复位高度）。
- ⚙️ **全功能独立通用开关，1 秒实时热更新**：所有融合参数与快捷手势均可在控制面板独立启停（未佩戴追踪器或未安装 OVRAS 的玩家也可按需开关），无需重启 SteamVR。同时完整保留原版**捏合点击防偏移、整手防抖、VRChat 射线交互修复与桌面串流码率调节**。

| 手腕追踪融合（上半部） | VRChat / OVR 快捷手势（下半部） |
|---|---|
| ![手腕追踪融合](docs/images/panel-wrist-fusion.png) | ![快捷手势增强](docs/images/panel-wrist-shortcuts.png) |

---

## 📖 简易使用手册

### 第一步：穿戴与软件准备

1. **穿戴追踪器**：佩戴好 PICO 体感追踪器（其中两个绑在左右手腕，用于提供全身与手腕追踪点位），在头显内完成追踪器校准。
2. **开启手势追踪（必做）**：在电脑端打开 **PICO 互联（PICO Connect）**，确保已开启 **手势追踪** 与全身追踪连接。没有开启手势追踪时，头显不会向电脑上报裸手骨骼数据。

---

### 第二步：一键安装（约 1 分钟）

1. 在右侧 **[Releases](../../releases/latest)** 下载单文件安装包 `PicoEnhancements.exe` 并双击运行（若弹出 Windows SmartScreen 提示，点击 **更多信息 → 仍要运行**）。
2. 跟随 **4 步安装向导** 完成安装：
   - **① 找到 PICO 互联**：自动识别本机 `PICO Connect` / `PICO Connect TMP` 目录。
   - **② 退出相关程序**：确保 PICO 互联（需从右下角托盘退出）、SteamVR、VRChat 已关闭，也可直接点击向导中的 **「帮我关闭」**。
   - **③ 安装增强**：点击 **「安装」** 并在管理员权限弹窗点“是”，程序会自动备份原文件并写入增强模块。
   - **④ 开始使用**：依次启动 PICO 互联与 SteamVR，放下实体手柄、抬起双手即可生效！桌面会生成 **「PICO 增强控制面板」** 快捷方式，随时打开调参。

![安装向导](docs/images/setup-wizard.png)

---

### 第三步：裸手操作与快捷手势速查表

| 手别 | 手势动作 | 触发效果 | 适用场景 |
|---|---|---|---|
| **右手** | 拇指 + 食指轻捏 | **右扳机（点击 / 拖拽）** | VRChat 菜单点击、UI 交互（自带防偏移） |
| **右手** | 四指弯曲握拳 | **右 Grip（抓取）** | 抓取物品 |
| **右手** | **3 秒内连续握拳 3 次** | **呼出 / 隐藏 OVR Toolkit** | 免手柄随时开关 OVR 桌面悬浮窗 |
| **右手** | **拇指 + 食指捏合保持 1 秒** | **5 秒倒计时后自动双按左右扳机** | **VRChat 全身追踪 T 姿势延时校准** |
| **左手** | 掌心朝上 + 拇指食指捏合 1 秒 | **打开 / 关闭 SteamVR 菜单** | 呼出 SteamVR Dashboard |
| **左手** | **握拳并上下移动手臂** | **按住左控制器 `Y` 键** | **OVR Advanced Settings 空间高度拉高 / 拉低** |

---

### 第四步：VRChat 全身校准与 OVR 软件配合技巧

1. **VRChat 裸手全身校准流程**：
   - 在 VRChat 打开快捷小菜单，点击 **校准全身追踪（Calibrate FBT）** 进入校准白球模型状态。
   - 将右手放在视野内，**拇指与食指捏合按住 1 秒**（启动倒计时后即可松开手指）。
   - 利用 **5 秒倒计时**（可在面板改为 2–10 秒）从容站直、双臂平举摆出标准 **T 姿势**，时间一到驱动会自动同时按下左右扳机完成校准！
2. **OVR Toolkit 窗口开关**：
   - OVR Toolkit 默认使用“快速双击双手 Grip”切换窗口编辑模式。只要在头显视野内用 **右手 3 秒内握拳 3 次**，即可一键呼出 OVR 窗口；再握拳 3 次即可隐藏。
3. **OVR Advanced Settings（OVRAS）高度拖拽**：
   - 在 SteamVR 的 OVRAS → `Bindings（按键绑定）` → `Motion` 中，确认 **Left Hand Space Drag** 绑定在左控制器的 **`Y` 键**（若还绑定了 Reset Height 双击，快速握拳两次即可复原高度）。
   - *注：如果你没有安装 OVRAS，可在控制面板关闭「左手握拳 → OVRAS 空间高度拖拽」，避免触碰游戏内的 Y 键功能。*
4. **手腕绑带角度微调**：
   - 不同玩家手腕绑带的佩戴朝向可能略有差异。如果双手自然垂在身侧（视线外）时觉得镜子里的手心偏前或偏后，打开控制面板调整 **「左 / 右手视野外手掌旋转微调」**（每次 ±15°~30° 试一下），约 1 秒即可在镜子里实时看到效果。

---

## 🛠️ 控制面板其他功能页

除新增的 **「手腕追踪融合」** 专页外，本版本完整包含以下三页增强功能：

| 手势与射线 | 整手防抖 | 桌面串流 |
|---|---|---|
| ![手势与射线](docs/images/panel-gestures.png) | ![整手防抖](docs/images/panel-smoothing.png) | ![桌面串流](docs/images/panel-desktop.png) |

- **手势与射线**：自定义左手呼出 SteamVR 菜单的保持时长与掌心倾角、右手捏合点击防偏移、模拟手柄射线俯仰下倾角，并屏蔽 PICO 原生易误触的系统手势。附带 VRChat 裸手射线交互补丁。
- **整手防抖**：基于 One Euro 自适应滤波平滑手部位置与旋转，静止不抖、快速挥手不拖影。
- **桌面串流**：自定义 PICO 互联“电脑桌面”目标视频码率（5–300 Mbps，不影响 VR 游戏串流本身的设置）。

---

## 💻 兼容性与卸载恢复

- **系统要求**：Windows 10 / 11 64 位、SteamVR、PICO 互联（PICO Connect）。
- **版本兼容**：已在 **PICO 互联 20.6.7**（串流服务 2.5.6.7）完整验证；其他新版 PICO 互联会自动通过 PE 结构特征以**兼容模式**安装。无法识别的非 PICO 文件会自动拒绝修改，确保安全。
- **一键卸载**：打开控制面板左下角 **「安装管理…」 → 「卸载并恢复原版」**（或在 Windows“已安装的应用”中卸载），即可用本机备份将 PICO 互联完整还原为原始状态。若 PICO 互联更新覆盖了驱动，重新打开本工具点一次“修复”即可。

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
- **Complementary Wrist + Optical Fusion:** Blends optical hand position (default 85%) with `LeftWrist`/`RightWrist` trackers (15%) inside camera FOV, and seamlessly anchors world-space bias for zero-snap wrist-tracker takeover when hands move near the chest, behind the back, or out of sight.
- **Natural Standby Palm & Smooth 31-Bone Finger Relaxation:** Smoothly transitions to a natural resting palm orientation and relaxes fingers to a clean straight pose over 300ms on FOV exit, suppressing edge-of-FOV finger hyper-extension flips.
- **Controller-Free VRChat / OVR Gesture Macros (Individually Toggleable):**
  - **Right-hand 3× fist within 3s:** Double-taps Left+Right Grip to toggle **OVR Toolkit**.
  - **Left-hand fist:** Holds Left `Y` (`/input/y/click`) for **OVR Advanced Settings** Space Drag.
  - **Right-hand thumb+index pinch held 1s:** Starts a 5s countdown so you can strike a T-pose, then pulses Left+Right Triggers simultaneously to confirm **VRChat Full-Body Tracking calibration**.
- All settings hot-reload within ~1s via the WinForms Control Panel. Builds out-of-the-box with `Build-All.ps1` using either Visual Studio 2022 Build Tools (`cl.exe`) or MinGW-w64 (`g++.exe`).
