# XAA/XSR 数据接口与 XGraphics 下一阶段架构（正式确认）

- 状态：架构已确认（仅确定方向与接口边界；本文档不实现任何新功能，不虚构最终 API）
- 日期：2026-09-27
- 更新：2026-10-20 —— 新增 Part II（§18–§25：闭源核心与开放平台生态规划）。本次更新仅修改本规划文档，未修改任何 C/C++ 源码、构建配置、许可证或现有接口。Part I（§1–§17）内容保持不变。
- 更新：2026-10-22 —— 新增 §18.1（闭源核心的平台解耦原则：长期设计原则）。仅补充本规划文档，未修改任何 C/C++ 源码、构建配置、许可证或现有接口；Part I 与 Part II 其余小节内容保持不变。
- 适用代码：`src/runtime/`（当前活跃运行时；`xraphics-1.1/1.2` 为历史快照，不在范围内）
- 关联文档：`docs/design/NEXT_GEN_ARCHITECTURE.md`（SDF + Mesh 几何架构）
- 代码占位：`src/runtime/xraphics/renderer/RenderInfo.h`、`src/runtime/xraphics/renderer/IRenderBackend.h`（见 §15）

---

## 0. 定位

本文档正式记录两件事：

1. **XAA/XSR 的统一数据接口架构**——XAA/XSR 如何接收渲染数据，谁提供数据，第三方如何接入。
2. **XGraphics 下一阶段核心架构方向**——X3D/X2D 对象系统、合成、Input、程序化渲染、光照、动画、xfawa 完整控制、配置迁移。

2026-10-20 起新增 **Part II（§18–§25）**：闭源核心与开放平台生态并存的长期规划——公开 SDK / 私有核心 / 平台适配层的分层、静态库交付的跨平台约束、能力协议、社区贡献闭环与实施阶段。Part II 是**规划**，除 S1–S5.1 已完成并有测试证据的内容外，其余均为方向而非现状。

本文档是**架构设计文档**：只确定边界、方向与接口位置。所有具体 API、字段名、数据结构、算法细节、性能数据，在真正实现对应系统时再根据实际代码与实际需求确定。未来开发应以本文档为方向，但允许调整最终 API。

---

## 1. XAA/XSR Data Interface（统一数据接收层 + 后端数据提供层）

XAA/XSR 采用**"统一数据接收层 + 后端数据提供层"**两层结构：

- XAA/XSR 本身只负责**接收统一格式的渲染数据**（Render Info）。
- 渲染后端作为**数据提供层**，负责产出并交付这些数据。

```
                XAA / XSR
                    ↑
            统一数据接收层（RenderInfo）
                    ↑
        ┌───────────┴───────────┐
        │                       │
  XGraphics 原生数据层      其他后端数据层
        │                       │
        ↓                       ↓
  原生 / 完整能力           可选适配能力
```

### 1.1 统一数据接收层

- XAA/XSR **不直接依赖任何后端内部变量**（例如 OpenGLBackend 的内部纹理/FBO），只通过统一数据接口接收数据。
- 数据内容最终覆盖 Color / Depth / Motion / Normal 等（**具体字段集合现在不锁定**）。
- 未来即使 XGraphics 增加 Vulkan、DirectX 或其他后端，架构保持稳定：

```
XGraphics Backend
        ↓
统一 Render Data / Render Info
        ↓
XAA / XSR
```

### 1.2 后端数据提供层

- XGraphics 后端是 XAA/XSR 的**原生数据提供者（native data provider）**，直接提供最完整、最原生的渲染信息，因此获得最完整的 XAA/XSR 能力。
- 其他渲染后端如果希望使用 XAA/XSR，需要自行实现（或通过官方 Adapter SDK 实现）对应的数据提供层。

### 1.3 设计原则（重要）

- **不把 XAA/XSR 写死成只能服务 XGraphics**——统一接口必须明确、可扩展。
- **同时不为兼容其他后端而削弱 XGraphics 的内部渲染信息**——XGraphics 原生路径永远是最完整的一条。
- 三档接入能力：
  - **XGraphics**：原生、最完整支持。
  - **使用官方 Adapter SDK 的后端**：降低接入成本，但能力取决于后端能提供的数据。
  - **完全自行实现适配层**：给高级用户最大自由度。

---

## 2. Backend Provider（XGraphics 原生支持现状）

源码事实（截至 2026-09-27）：

- XAA 已实现于 OpenGL 显示后端：AA 模式枚举 `AA_NONE/AA_FXAA/AA_MSAA2/AA_MSAA4/AA_SMAA/AA_XAA/AA_XAA4`（`OpenGLBackend.h:249`）。XAA 为 geometric coverage approximation：2x 内部分辨率 supersample 光栅化 + 边缘分析 + 方向性重建上采样（`OpenGLBackend.cpp:490/531/597`），由环境变量 `XFAWA_MESH_AA=xaa|xaa4` 启用。FXAA/SMAA 为第三方算法移植（FXAA 3.11、iryoku SMAA 1x）。
- **XSR 尚未实现**。当前上采样使用 FSR1 EASU/RCAS（`OpenCLBackend.cpp:374/508/1993`，`RunFSR`），由 `XFAWA_MESH_FSR=easu|rcas` 启用。T3 实测结论：FSR 计算上采样代价高，XSR 仅在目标分辨率远大于 1080p 时才有意义（`test_results/t3/T3_REPORT.md` Q6）。
- **关键缺口（正是本架构要解决的）**：当前 XAA 直接读取后端内部纹理（`texture_`），没有统一 Render Info 数据通道。未来 XAA/XSR 开发时，数据获取必须收敛到统一接口，而不是继续依赖某个 backend 内部变量。

---

## 3. Adapter SDK（官方 XAA/XSR Adapter SDK，占位）

未来提供官方 XAA/XSR Adapter SDK。**名称、具体 API、数据结构全部留作占位，本文不确定最终 API。**

定位：

- SDK 的作用**不是**让任何渲染器自动获得 XGraphics 的全部能力，而是**降低其他渲染器接入 XAA/XSR 的开发复杂度**。
- 第三方渲染器原本需要自行完成：

```
获取 Color → 获取 Depth → 获取 Motion → 获取 Normal → …
        ↓
转换成 XAA/XSR 数据格式
        ↓
接入 XAA/XSR
```

- 官方 Adapter SDK 可负责：通用数据转换、接口适配、生命周期/接口连接、其他通用接入工作。

**硬性边界**：

- SDK **不能凭空生成后端本身不存在的渲染信息**。后端没有 Motion、Normal 等信息时，SDK 不保证该后端获得完整 XAA/XSR 能力。
- 本次不实现完整 Adapter SDK，不创建任何 SDK 代码文件。

---

## 4. XGraphics Architecture（下一阶段总体架构）

```
XGraphics
│
├── Window
├── Input
├── X2D
├── X3D
├── Scene
├── Lighting
├── Animation
├── Render / Config
└── XAA / XSR
```

- **XGraphics 负责提供能力，xfawa 负责组合和控制这些能力。**
- 不为每一种能力新增 xfawa 语言关键字。优先使用 xfawa 已有的：变量、对象、成员访问、函数、条件、循环、数组、表达式、运行时状态来控制 XGraphics。
- 各能力的关系：X3D 负责 3D 世界，X2D 负责屏幕空间内容，统一 Input 提供输入，Lighting/Animation 是可被 xfawa 控制的独立能力，Render/Config 是配置入口，XAA/XSR 通过统一数据接口消费渲染信息。

---

## 5. X3D Object Model

X3D 逐步形成统一对象模型。

**现状（源码事实）**：

- `x3d.*` 预设（box/sphere/plane/cylinder/capsule/cone/torus/mesh）经 codegen 调用 `xr_add_scene_object` 加入统一场景（每帧循环体内调用，全量重建——该问题由 NEXT_GEN_ARCHITECTURE.md 的持久化 Scene 方案解决）。
- Camera 已有可运行时控制路径：`xr_camera_create/move/look/get_*`（`xfawa_llvm_codegen.cpp:304-312`），`camera.move.forward(d)`、`camera.look(yaw=..., pitch=...)` 等行为可用。
- **对象属性赋值（`body.position = (...)` 等）尚未实现。**

**目标**：创建出来的对象可被 xfawa 持有、访问、修改、控制。

```
x3d primitive
      ↓
X3D Object
      ↓
xfawa 持有
      ↓
访问 / 修改 / 调用 / 运行时控制
```

概念示例（**不是最终 API，具体属性名/方法名/数据结构实现时再定**）：

```
body.position = (...)
body.color = #FF0000
body.visible = false
camera.look(...)
camera.move.forward(...)
```

- 不为不同类型对象分别创造大量特殊语言关键字。
- 相机"snap back"教训已记录：camera 创建必须在每帧循环外（`xfawa_llvm_codegen.cpp:3116-3119`），未来对象系统设计时保持此约束。

---

## 6. X2D Object Model

X2D 与 X3D 采用**同样的对象控制思想**。

**现状（源码事实）**：

- `x2d.*` 预设（line/rect/roundRect/circle/ellipse/arc/polygon/image/text）经 codegen 转成 `xr_draw_rect` / `xr_draw_text`（`xfawa_llvm_codegen.cpp:3348/3493`），渲染为 GDI DIB 上的彩色矩形/文本标签。
- 对象绑定到 xfawa 变量（`panel = x2d.rect(...)`），但**属性赋值路径（`panel.position = ...`、`text.text = "Hello"`）尚未实现**。

**目标**：X2D 创建出来的对象能够由 xfawa 程序直接控制（创建 → 持有 → 访问 → 修改 → 调用 → 运行时控制）。

概念示例（**不是最终 API**）：`panel.position = (...)`、`panel.size = (...)`、`text.text = "Hello"`、`button.visible = false`。

- 具体 API 本文档不虚构、不锁死。
- X2D/X3D 对象系统应共享同一套"对象句柄 + 属性 + 行为"的控制机制，而不是各自一套。

---

## 7. X2D/X3D Composition（合成）

XGraphics 逐步支持在同一个最终窗口中组合 X3D 与 X2D。

**目标渲染关系**：

```
X3D Scene
    ↓
3D Render
    ↓
X2D Layer / UI
    ↓
Final Frame
    ↓
Display Backend
```

**基本原则**：X3D 负责 3D 世界（人物、场景、相机、光照），X2D 负责屏幕空间内容（血条、按钮、背包、对话框、准星）。

**现状（源码事实）**：当前管线已具备部分能力——x3d 对象经统一场景渲染（OpenCL/CPU 路径），x2d 对象经 GDI DIB 合成，最终经 OpenGL 纹理上屏；但 X2D 是在 3D 结果上以屏幕空间矩形/文本直接合成，尚未形成独立的"X2D Layer"层级概念。

**本次不重写渲染管线**。若未来实现合成系统，应基于上述层级关系，并保持现状可用作为回退。

---

## 8. Input（统一 Input）

XGraphics 逐步形成统一 Input 层：

```
Input
├── Keyboard
├── Mouse
└── Gamepad
```

**目标**：X3D、X2D、游戏逻辑都通过统一 Input 系统获得输入信息，不各自维护互相冲突的输入系统。

**分层**：

```
底层 Input
    ↓
X2D/UI
    ↓
UI Event
```

概念示例（**不是最终 API**）：`if keyboard.w { ... }`、`if mouse.left { ... }`；UI 层产生更高层事件，例如 `if button.clicked { ... }`。

**现状（源码事实）**：keyboard（`keyboard.w/a/s/d/space/shift/ctrl`）与 mouse（`mouse.x/y/dx/dy/left/right/middle/wheel`）输入已存在；UI 按钮/点击事件已有基础（`XRAnimationTrigger`）。Gamepad 尚无。本次只记录架构目标，不实现完整 Input 系统。

---

## 9. Procedural / Batch Rendering（程序化 / 批量生成）

**原则**：XGraphics 不为每一种复杂场景增加专用 API。

- 反例（禁止）：用户要 16×16 平台就强制设计 `x3d.platform(16, 16)`。
- 正确方向：优先让 xfawa 自己的循环、变量、对象系统完成程序化生成：

```
for x in ... {
    for z in ... {
        ...
    }
}
```

**XGraphics 的职责**：高效处理大量对象和渲染数据。

**现状（源码事实）**：stress 128/4096/65536 对象压测已存在；NEXT_GEN_ARCHITECTURE.md 已规划 SpatialHashGrid/chunk/脏标记等规模化路径。instance/batching/static scene/mesh merge 等批量机制，**未来根据实际 benchmark 再考虑**，本次不提前实现。

---

## 10. Lighting（光照系统）

XGraphics 建立清晰、可扩展的光照对象/数据模型，逐步把光照从"渲染器内部固定逻辑"发展为**可被 xfawa 控制的 XGraphics 正式能力**。

**现状（源码事实，不重写现有算法）**：

- 光照固定在渲染器内部，光源参数硬编码：
  - OpenCL 路径 `sdLightPixel`（`OpenCLBackend.cpp:191-208`）：ambient 0.25 + diffuse 0.95×shadow + specular 0.35 + rim。
  - 内核内 12 步软阴影 + 4-tap AO（见 NEXT_GEN_ARCHITECTURE.md §1.3）。
  - sky light：`meshPathSkyColor`（`xfawa_winrt.cpp:1634`）天空渐变。
  - CPU 路径有对应实现（与 NEXT_GEN 文档记录的 SDF 单源方案相关：公式已收敛到 `kernels/sd_primitives.cl`，光照仍内联在两处路径中）。
- **无光照对象、无 Light API**——光源方向/颜色/强度目前不可由 xfawa 控制。

**目标**：光照成为 XGraphics 正式能力，能由 xfawa 创建、访问、修改、运行时控制。

概念示例（**不是最终 API**）：

```
sun = x3d.light.directional(...)
lamp = x3d.light.point(...)

sun.direction = (...)
sun.color = (...)
sun.intensity = ...

lamp.position = (...)
lamp.color = (...)
lamp.intensity = ...
```

**本次不虚构/不锁定**：最终 light 类型列表、最终字段名称、底层光照结构、shader 数据布局、最大光源数量、性能数据。本次不重写现有光照算法。

---

## 11. Animation（动画系统）

XGraphics 逐步建立**独立于具体渲染 primitive** 的动画能力：对象属性随时间变化。

目标范围（都可能成为动画目标，**不锁定**）：position、rotation、scale、color、light intensity、camera parameters。

设计方向（或其他更合理的结构，**不锁定**）：

```
Object
  ↓
Property
  ↓
Animation
  ↓
Time
```

**现状（源码事实）**：

- 存在 `XRAnimation` 结构（`xfawa_winrt.cpp:23-33`）：UI 窗口/按钮属性动画（initialValue/targetValue/currentValue/progress/duration），整数值（像素）、线性插值。
- **无** keyframe API、easing API、timeline API、动画文件格式、skeletal animation——这些**本次不虚构**，除非实现时确认需要。

**本次只确定**：动画应成为 XGraphics 的独立能力，并且最终能够被 xfawa 程序控制（创建 → 持有 → 控制 → 运行时修改）。

---

## 12. xfawa Control Model（xfawa 完整控制）

**"完整控制"的定义**：

- 完整控制 ≠ 把 XGraphics 所有 C++ 内部函数全部暴露给 xfawa。
- 完整控制 = **对于一个属于 XGraphics 公共能力的功能，xfawa 原则上应该存在一条原生控制路径**。

**控制链**（六个环节）：

```
创建 → 持有 → 访问 → 修改 → 调用 → 运行时控制
```

概念示例（**不是最终 API**）：

```
object = x3d.xxx(...)
object.property = value
object.method(...)
if condition { object.property = another_value }
```

**层次关系**：

```
XGraphics Internal Implementation
              ↓
      XGraphics Public Capability
              ↓
          xfawa API
```

而不是：

```
C++ Internal Function
        ↓
每个函数都直接映射成 xfawa API
```

**不需要暴露给 xfawa 的内部实现细节**：OpenGL framebuffer 创建、内部 shader 管理、内部 GPU buffer 管理、内部 backend 函数、内部资源生命周期。

**控制范围（覆盖）**：

| 类别 | 内容（字段/行为仅为概念示例，不锁死） |
|---|---|
| 对象 | X3D Object、X2D Object、Camera、Light、Scene、UI |
| 属性 | position、rotation、scale、color、visibility、material、camera parameters、light parameters、animation state |
| 行为 | move、rotate、look、add/remove、animation control |
| 渲染配置 | 当前大量环境变量属于这一层（见 §13） |

**Control Boundary（新增功能的检查标准）**：

以后新增 XGraphics 功能时，逐项检查：

1. 能否创建？
2. 能否由 xfawa 持有？
3. 能否访问？
4. 能否修改？
5. 能力调用？
6. 能否运行时控制？

如果一个公共 XGraphics 能力只能通过 C++ 使用而 xfawa 没有对应控制路径，应记录为 **xfawa control gap**。但**不因此把 C++ 内部实现细节全部暴露出来**。

**现状示例（源码事实）**：Camera 六环节已基本具备（xr_camera_* API）；x3d/x2d 普通对象目前缺"修改/运行时属性控制"路径（control gap）；Light 目前缺全部六环节（control gap）。

---

## 13. Configuration（环境变量 → xfawa 正式语法）

**原则**：环境变量应逐步从"外部控制入口"变成"xfawa 原生配置入口"。不把每一个配置项都变成新的 xfawa 关键字。

**现状（源码事实，截至 2026-09-27，非穷尽列举）**：

| 类别 | 环境变量 |
|---|---|
| Mesh 路径 | `XFAWA_MESH`、`XFAWA_MESH_SELFTEST`、`XFAWA_MESH_SYNC`、`XFAWA_MESH_RES`、`XFAWA_MESH_BLIT`、`XFAWA_MESH_AA`、`XFAWA_MESH_FSR`、`XFAWA_MESH_FSR_SHARP` |
| Present / 显示 | `XFAWA_PRESENT_FILTER`、`XFAWA_PRESENT_BENCH`、`XFAWA_PRESENT_OPT`、`XFAWA_NO_VSYNC`、`XFAWA_NONE_ORIGINAL`、`XFAWA_NONE_BLIT_RESOLVE`、`XAA_SKIP_FINAL`、`XAA_NEAREST_UPSAMPLE`、`XAA_DEBUG` / `XFAWA_XAA_DEBUG` |
| Profiling / Debug | `XFAWA_PROFILE_FRAME`、`XFAWA_PROFILE_DYNAMIC`、`XFAWA_PROFILE_EXTRACT`、`XFAWA_DETAILED_PROFILE`、`XFAWA_DYNAMIC_BENCH`、`XFAWA_DYN_SECS`、`XFAWA_BENCH_FRAMES`、`XFAWA_DIAG_LAUNCH`、`XFAWA_DIAG_TAG`、`XFAWA_SHOW_FPS`、`XFAWA_SAVE_FRAME`、`XFAWA_SAVE_TAG`、`XFAWA_WINDOW` |

概念示例（**不锁死最终语法**）：`render.aa = xaa`、`render.scale = 0.75`、`debug.fps = true`。

**目标优先级链**（具体优先级需根据现有代码进一步确定）：

```
Default
   ↓
Environment / External Configuration
   ↓
xfawa Configuration
   ↓
Runtime Modification
```

---

## 14. Future Backend Expansion（多后端扩展）

- 当前 `IRenderBackend` 抽象已支持 CPU（reference）/ OpenGL（display + raster）/ OpenCL（compute）与可插拔降级。
- 未来 Vulkan、DirectX 或其他后端接入时：
  - 几何/渲染架构保持：`XGraphics Backend → 统一 Render Data → XAA/XSR`。
  - 新后端是 XAA/XSR 的**原生数据提供者**（实现统一数据接口），或通过官方 Adapter SDK / 自行适配层接入。
  - 新后端不削弱 XGraphics 现有原生路径。
- 注意（详见 Part II §19）：**操作系统平台与图形 API 是两个独立维度**——支持 Linux 不自动等于支持 Vulkan；支持 Android 也不自动等于完成 OpenGL ES 适配。平台支持状态以 Part II §23 Phase E 的能力矩阵为准。

---

## 15. 本次确定的代码占位（XAA/XSR 空接口）

本次在代码中固定了统一 Render Info 数据通道的接口位置，**未来开发 XAA/XSR 时直接从这里继续**：

- **新增**：`src/runtime/xraphics/renderer/RenderInfo.h`
  - `RenderInfo`（占位结构体，字段集合未锁定）+ `IRenderInfoProvider`（统一数据接收层占位接口，`AcquireRenderInfo()` 返回 nullptr）。
  - 文件头注释含架构图与 TODO(XAA/XSR) 说明。
- **修改**：`src/runtime/xraphics/renderer/IRenderBackend.h`
  - include 上述占位头文件。
  - 新增占位虚函数 `AcquireXAAXSRRenderInfo()`（默认返回 nullptr，无任何行为，无人调用）。

占位要求已满足：不实现实际功能、不改变渲染行为、不接入 XAA/XSR 算法、无新依赖、命名体现"XGraphics → XAA/XSR 的渲染数据提供"、无 hack/backdoor 命名。

---

## 16. C++ SDK 与 xfawa 的关系

未来如果 XGraphics 提供 C++ SDK：

```
                 XGraphics Core
                 /            \
                /              \
          xfawa API          C++ SDK
```

- 两者控制**同一个** XGraphics 核心。
- C++ SDK 是第二种使用 XGraphics 的方式，**不意味着** xfawa 无法控制 XGraphics。
- 目标仍然是：XGraphics 的公共能力应该能够被 xfawa 原生表达。

---

## 17. 禁止事项（适用于未来开发前）

在真正实现以下系统前，不要提前实现/锁死：XAA 算法、XSR 算法、完整 Adapter SDK、最终对象属性 API、完整光照新系统、完整动画新系统、完整 Input 系统、完整批处理系统、完整 X2D/X3D 合成重构、全部 C++ 内部函数暴露、虚构 benchmark/性能数据。

未来开发顺序上应遵守本文档的边界：架构方向已定，最终 API 实现时再定。

---
---

# Part II：闭源核心与开放平台生态规划（2026-10-20 新增）

**状态标记约定**（Part II 全部小节适用）：

- 【事实】——已实现并有测试证据支持（源码 + 回归/测试记录）。
- 【原则】——已确定的设计原则，未来实现必须遵守。
- 【目标】——尚未实现的架构目标。
- 【假设】——需要通过实验验证的假设。
- 【待定】——暂时无法确定、应留待 XSR 实现或实际实验后决定的问题。

Part II 与 Part I 的关系：Part I 定义 XAA/XSR 的数据接口架构与 XGraphics 能力方向；Part II 定义这些能力在"闭源核心 + 开放平台生态"模式下的工程组织方式。两者共同构成规划，除标注【事实】的内容外均未实现。

---

## 18. 核心目标：闭源核心与开放平台生态并存

【原则】xraphics 的长期组织目标是：

- **XAA（Xraphics Anti-Aliasing）核心实现保持闭源。**【事实——XAA 已实现于私有渲染器（OpenGLBackend），经 S1–S5 回归验证；闭源属发布策略】
- **XSR 核心实现保持闭源。注意：XSR 目前仍处于文档与代码占位阶段（`RenderInfo.h` 占位接口，`AcquireXAAXSRRenderInfo()` 恒返回 nullptr），尚未有真实算法实现。**【事实（现状）+ 原则（闭源意图）】
- **平台适配层、必要的公开接口、适配器开发文档、接口测试及示例可以开源**，允许社区贡献跨平台支持。【原则】
- 核心算法源码、私有实现细节和私有构建权限由项目所有者控制。【原则】
- 最终由项目所有者控制核心与适配器的**集成、构建、验证和发布**。【原则】
- **保持当前静态库交付方式作为近期默认方案**（`xraphics.lib` 静态库 + 公共头文件，编译器经 `exeDir/internal/xraphics.lib` 解析——见 §20）。不为该规划立即改为动态库。【事实（现状）+ 原则】
- 未来可以评估动态库等其他交付形式，但这只是可选方向，不是当前必须实施的变更。【目标】

**目的**：让社区能够帮助 xraphics 扩展平台支持，同时避免必须公开 XAA/XSR 核心源码才能开展跨平台开发。【原则】

**为什么可行（现状依据）**：S1–S5 的渐进解耦已经把"平台职责"与"渲染算法"分离出可操作的接缝——`IRenderBackend.h` 已脱离 `windows.h`（S4），平台句柄抽象（`XrWindowHandle`/`XrSurfaceHandle`）已建立（`XrPlatformWin32.h`，S4），OpenGL 平台组件（`XrGLSurface`，S5）经探针证明可在不链接渲染器与 `xfawa_winrt` 的情况下独立编译链接。诊断模块（S2）与 CPU 桥接（S3）已独立。【事实——各项均有探针与三模式回归证据】

### 18.1 闭源核心的平台解耦原则（长期设计原则，2026-10-22 新增）

【原则——长期架构方向。不代表当前已实现，也不代表技术细节已经确定。】

**总体目标**：未来的 XSR 等闭源核心模块，应尽可能与具体操作系统和平台实现解耦；通过开源适配层连接闭源核心与不同平台，让社区可以参与 Windows、Linux、Android 等平台的适配工作，而不必获得闭源算法的源代码。【原则】这是 §18 生态目标在**核心自身可移植性**维度的补充——§20 约束静态库交付的跨平台边界，本节约束核心设计与实现的平台纪律；两者互补，不互相替代。

**开源适配层与闭源核心的分工**：

- 闭源核心：
  - 保存开发者决定闭源的核心算法和内部实现。【原则——与 §18/§24 一致】
  - 尽可能通过稳定、明确的接口与外部交互。【原则】
  - **不应在算法实现中无必要地直接依赖特定操作系统。**【原则——本节新增强化的设计纪律；§20 第 4 条的现有平台专用依赖清单是其审计对象，随实现演进持续核对】
  - 是否包含 GPU 运算、图形 API 调用、纹理管理或其他平台相关能力，目前尚未确定。【待定】
- 开源适配层：
  - 负责连接平台能力与闭源核心，在必要时处理平台差异、资源交接、图形接口适配等工作。【原则——细化 §19.3 的职责表述】
  - 为社区提供参与跨平台开发的入口。【原则——与 §18/§22 一致】
  - 具体职责应根据未来核心的真实实现需求确定；不要现在就假定必须采用某一种 GPU 或图形 API。【原则——与 §19.4"操作系统平台与图形 API 是两个独立维度"互补】

**接口与兼容性**：未来可以研究使用稳定的跨模块接口，将闭源核心与开源适配层分离。【目标】接口形式、ABI、资源生命周期、错误处理、版本兼容机制及平台能力查询等细节，应在 XSR 开始实际实现并明确需求后再设计；不要在本阶段提前制定未经验证的接口规范。【原则——时序上与 §23 Phase B（适配器侧最小公开接口）和 Phase F（XSR 实现后扩展能力协议）衔接：前者服务现有渲染栈的适配器接入，后者才是闭源核心 ↔ 适配层接口的最终设计时机，两者对象不同，不冲突】

**跨平台构建策略**：目标是尽可能复用闭源核心的实现，由开源适配层处理平台差异。【目标】但不能假定同一个已编译的 Windows 二进制文件可以直接在 Linux 或 Android 上运行；如果未来核心包含平台相关依赖，仍需根据实际情况决定是否为不同平台构建对应二进制，或采用其他兼容方案。【原则——完整约束见 §20 第 1–3 条，此处不重复】

**当前阶段的限制**：XSR 尚未实现，其内部算法、GPU 使用方式、图形 API 依赖、输入输出格式及性能要求均未确定。【事实（现状）】因此：

- 只记录架构方向和设计原则，不将任何尚未实现的功能描述为已经存在。【原则——与文档开头状态约定一致】
- 不提前承诺一定使用 GPU、OpenGL、Vulkan、OpenGL ES 或特定计算 API。【待定】
- 不为满足本原则而立即重构 xraphics；不改变现有项目的闭源策略、许可证或发布方式。【原则】
- 不把未来可能采用的方案写成已经作出的最终技术决定。【原则——与【待定】状态约定一致】

---

## 19. 目标架构：五层逻辑分层与实现状态

【目标——分层为规划；每层的现状标注以源码为准】

```
┌─────────────────────────────────────────────────────────┐
│  Public SDK / Public API（公开接口）                      │
├─────────────────────────────────────────────────────────┤
│  Platform Adapter（平台适配层，社区可开发）               │
├─────────────────────────────────────────────────────────┤
│  Graphics Backend（图形 API 实现）                       │
├─────────────────────────────────────────────────────────┤
│  Private Core（闭源：XAA/XSR/核心渲染决策）               │
├─────────────────────────────────────────────────────────┤
│  Private Build & Release（项目所有者控制的构建与发布）     │
└─────────────────────────────────────────────────────────┘
```

### 19.1 Public SDK / Public API

【目标（公开形态）；部分要素已有代码雏形】

职责：公开稳定、可供社区使用的接口——必要的数据类型与接口声明、后端注册/初始化/能力查询/错误处理契约、资源/上下文/呈现等平台适配所必需的抽象、接口版本与兼容性约定。

边界：**不得为了保密而隐瞒适配器正常工作所必需的信息；也不得在公开接口中无必要地泄露 XAA/XSR 的内部算法实现。**

现状：【事实】`IRenderBackend.h`（无 windows.h，不透明平台句柄契约）与 `RenderTypes.h`（私有数据类型独立头）已具备"公开接口头"的形态；`RenderInfo.h` 占位即未来统一数据通道的接口锚点（§15）。【目标】"接口版本与兼容性约定"尚未建立；当前 `IRenderBackend` 虚接口仍是内部接口（修饰名随实现变化），公开化需要独立的版本化 C 接口或稳定 ABI 设计——尚未实现。

### 19.2 Private Core

【事实（闭源范围界定）+ 原则】

职责：闭源的核心渲染逻辑——XAA 私有算法及实现；未来 XSR 的私有算法及实现；核心渲染决策与必要私有数据处理；对平台能力的判断及功能启用/禁用/降级决策。

现状：【事实】XAA 算法、着色器与 aa_ 状态全部位于 `OpenGLBackend`（私有渲染器，S5 后保持私有——`MergeSSAACoverageN` 仅存在于其 .cpp 的静态函数中）；SDF/Mesh 链（SDFScene/SurfaceExtractor/OpenCL kernels/生成物）同样私有。**XSR 当前不存在任何算法实现**——不得把未来能力描述成现有能力。

### 19.3 Platform Adapter

【部分完成——Windows 适配已成形；其他平台尚未实现】

职责：窗口及图形上下文的创建与管理、平台相关资源管理、呈现/交换缓冲区/必要同步、平台能力探测、错误报告与生命周期管理。

要求：平台适配器应尽量可以在**不接触 Private Core 源码**的情况下开发、编译和测试。【原则】

现状：【事实】Win32 适配已成形：`XrPlatformWin32.h`（HWND/HDC 映射 + 句柄契约文档）、`XrGLSurface`（WGL 上下文/呈现管线/PBO 读回，S5 探针证明可独立编译链接）、窗口/消息循环/输入（`xfawa_winrt.cpp`，尚未抽出——属 S6 范围）。Linux/Android 适配头**不存在**。

### 19.4 Graphics Backend

【事实（现有后端）+ 目标（未来后端）】

职责：具体图形 API 的实现——现有 OpenGL（Windows/WGL）后端、CPU 参考后端、OpenCL 计算后端；未来**经过实际开发和验证**的 OpenGL ES 或其他后端。

**必须明确区分操作系统平台与图形 API 两个维度**：支持 Linux 不自动等于支持 Vulkan；支持 Android 也不自动等于已经完成 OpenGL ES 适配。【原则】计划中的后端不得写成已支持——截至本文档更新日，经实际构建与运行验证的后端仅有 Windows 平台上的 OpenGL（显示/光栅）、CPU（参考）与 OpenCL（计算）组合。【事实】

### 19.5 Private Build & Release

【原则；现状已有雏形】

职责：项目所有者控制的构建与发布流程——为目标平台/架构构建闭源核心；集成经审核的公开平台适配器；生成静态库、公共头文件、依赖清单及集成说明；执行私有核心集成测试、渲染回归测试与发布前检查；控制正式发布权限。

现状：【事实】静态库构建（CMake `xraphics` 目标 → `build/Release/internal/xraphics.lib`）与编译器链接解析（`exeDir/internal/xraphics.lib`）已存在；渲染回归测试已自动化（`tools/regression_free_roam.ps1`，none/xaa/xaa4 三模式基线）。【目标】面向多平台/多架构的发布流水线尚未建立。

社区可以独立开发和测试适配器，但**不默认拥有**闭源核心源码、私有构建环境或发布权限。【原则】

---

## 20. 静态库交付模式的跨平台约束

当前默认交付方式是静态库，最终与用户程序编译或链接。【事实】

【原则——以下 6 条为静态库模式的硬性约束，适用于未来所有平台规划】

1. **Windows 静态库不能直接用于 Linux 或 Android 目标平台。** 每个 `xraphics.lib` 只对其构建时的目标平台与架构有效。
2. **每个平台和目标架构都需要匹配的核心构建产物及对应依赖**（C 运行时、图形 SDK、导入库等均按平台提供）。
3. **仅有平台适配器并不意味着闭源核心已经具备该平台的跨平台编译能力**——核心自身的可移植性必须独立确认。
4. **核心中仍存在的平台专用依赖需要先识别并逐步隔离。** 当前清单（2026-10-20 源码核对）：
   - `xfawa_winrt.cpp`：窗口/消息循环/输入/GDI 合成（Win32 专属，S6 待抽取）；
   - `OpenGLBackend` + `XrGLSurface`：WGL 上下文/`wglGetProcAddress`/`wglSwapIntervalEXT`/`SwapBuffers`（OpenGL-Windows 绑定）；
   - `CPUBackend.h`：直接包含 `windows.h`（内部 DIB 成员）；
   - `OpenCLBackend.cpp`：直接包含 `windows.h`（QPC 计时）；
   - `diag_launch.h`/`xr_diag_launch.cpp`：HWND/HDC 诊断钩子（Win32）。
   - 已确认无 Windows 依赖的接口头：`IRenderBackend.h`、`RenderTypes.h`、`RenderInfo.h`（S4/S5 验证）。
5. **平台无关架构不代表所有 GPU 算法、着色器或图形 API 实现天然可移植**——XAA 着色器基于 GLSL 1.20 兼容 profile 与固定管线假设，跨图形 API 需要分别验证。
6. **社区适配器完成后，项目所有者仍需通过实际构建和集成测试，确认其能够与闭源核心正常工作**（见 §22）。

**不得承诺"一份静态库支持所有平台"。**【原则】

---

## 21. 能力协议（Capability Protocol）与未来 XAA/XSR

【目标——机制为规划；能力类别为未来评估项，不代表已实现或已确定全部需要】

规划一种**由后端提供真实能力信息、由 Private Core 据此决定功能启用或降级**的机制。能力信息未来可能涉及：

- 深度数据及其格式、坐标空间和有效性；
- 运动向量及其约定；
- 历史帧及其生命周期；
- 着色器能力、资源格式、同步机制；
- 核心算法需要的其他渲染信息。

与 Part I 的关系：该机制是 §1"统一数据接收层"的**能力申报侧**——数据通道（`RenderInfo.h` 占位）承载实际数据，能力协议声明后端能提供哪些数据。当前占位接口（`AcquireXAAXSRRenderInfo()` 恒 nullptr）就是这条通道的锚点，未来开发从这里继续。

**规则**：【原则】

1. 适配器只能报告**实际具备**的能力，禁止为了通过测试而虚报。
2. "支持深度缓冲"≠ 已经提供 XSR 所需的**有效**深度数据（格式/精度/时序）。
3. "存在运动向量"≠ 格式、坐标空间和时间对应关系符合 XSR 的需求。
4. Private Core 应依据真实能力选择可用路径，必要时明确禁用或降级（现有"可插拔降级"机制的延伸）。
5. 在 XSR 实际算法尚未确定之前，**不提前固化过度复杂的能力接口**。
6. 优先保持现有 XAA 的行为和回归基线不变（`tools/regression_free_roam.ps1` 三模式基线为守门标准），再逐步评估未来 XSR 的数据需求。【事实——基线已验证】

---

## 22. 社区贡献与测试闭环

【目标——长期路线图，未实施】

```
1. 发布公开接口、适配器示例、开发文档和接口测试
2. 社区实现新的平台适配器
3. 公开构建 + 接口一致性测试（编译、资源生命周期、错误处理、能力报告）
4. 项目所有者审核并合并贡献
5. 项目所有者控制的构建系统将适配器与闭源核心链接
6. 真实平台集成测试、画面正确性测试、性能回归测试
7. 验证通过后发布该平台的静态库和集成材料
```

**模拟核心 / 适配器测试宿主**：【目标】可以考虑制作一个模拟核心（mock core）或适配器测试宿主，让社区不需要获取真实闭源核心，也能验证适配器是否遵守公开契约（编译、资源生命周期、错误路径、能力申报诚实性）。

**必须注明**：【原则】模拟核心通过测试**不代表**真实闭源渲染器已经成功运行；第 6 步的真实集成测试仍然不可省略，两者不可互相替代。

---

## 23. 实施阶段路线（Phase A–F）

【目标——以下全部是**建议路线**，不是已经完成的任务；只有 Phase A 中标注"已有证据"的部分是事实】

**Phase A：现状审计**
- 记录 S5 已完成的职责分离。【事实——已完成并有探针证据】
- 审计剩余 Windows API、WGL、OpenGL 和平台专用依赖（§20 清单的逐符号细化）。
- 列出公共接口、内部接口和闭源核心之间尚未明确的边界。
- 不进行大规模重构。

**Phase B：稳定最小公开接口**
- 从当前实际需要出发定义接口。
- 避免提前为未知平台和未实现的 XSR 设计过度复杂的抽象。
- 明确接口版本、错误处理、资源生命周期和能力报告规则。

**Phase C：适配器独立测试**
- 设计公开的接口一致性测试。
- 评估模拟核心或测试宿主（§22）。
- 验证社区能否在不接触 Private Core 的情况下开发适配器。

**Phase D：第一个额外平台的真实构建**
- 选择**一个**现实可行的平台进行验证，不同时承诺所有平台。
- 先确认闭源核心可以针对该平台编译。
- 再验证适配器、核心、图形后端及依赖能够正确链接和运行。
- **不得仅用 CI CPU 渲染一张 BMP 就宣称完整 GPU 渲染支持成功。**
- 条件允许时使用真实目标设备或真实 GPU 环境验证。

**Phase E：逐步扩展平台**
- 在第一个额外平台成功后，再评估其他平台。
- 为每个平台维护明确的能力矩阵、构建状态、已知限制和测试证据。
- 不把操作系统支持与图形 API 支持混为一谈。

**Phase F：XSR 实现后再扩展能力协议**
- 先完成必要的技术研究和真实实现。
- 根据 XSR 实际需要的数据和 GPU 能力，扩展公开能力协议与私有核心。
- 使用真实画质、性能、资源占用和伪影测试验证。
- **在未取得结果前，不得声称 XSR 已达到或超过 FSR/DLSS。**

---

## 24. 闭源与知识产权边界

【原则】

- 核心源码、私有构建权限和正式发布权限由项目所有者控制。
- 公开接口和社区适配器**不应要求公开 XAA/XSR 实现**。
- 闭源并不意味着二进制无法被逆向分析，**不得承诺绝对保密**。
- 公开适配器、SDK 和社区贡献的许可证应**单独明确**（当前仓库整体为 MIT，公开发布前需为不同文件组明确各自的许可，见第一阶段审计记录）。
- 贡献指南应明确贡献代码的授权范围、版权归属和后续使用权限；**不得默认所有社区贡献都自动归项目所有者独占**。
- 如未来考虑专利、商业秘密或商业授权，应另行评估适用法律及成本——本文档不作出法律结论。

---

## 25. 文档状态分类与下一步行动

**状态分类总览**（Part I + Part II 合并视图）：

| 类别 | 内容 |
|---|---|
| 已实现并有测试证据【事实】 | XAA/XAA4（三模式回归基线逐字节验证）；S1–S5.1 平台/算法解耦（接口头无 windows.h、XrPlatformWin32 句柄契约、XrGLSurface 独立链接探针、诊断/CPU 桥接独立 TU）；渲染回归自动化（tools/regression_free_roam.ps1）；静态库构建与链接解析 |
| 已确定的设计原则【原则】 | §1.3 数据接口三档接入；§3 SDK 不凭空造数据；§18 闭源/开发生态边界；§18.1 闭源核心平台解耦原则；§20 静态库跨平台约束；§21 能力协议六规则；§24 知识产权边界 |
| 尚未实现的架构目标【目标】 | 统一 Render Info 数据通道实体化；Adapter SDK；能力协议；版本化公开接口；Linux/Android/其他平台适配；模拟核心/测试宿主；XSR 算法本身；X2D 独立 Layer 合成；对象属性赋值路径；Light/Animation/Input 完整能力 |
| 需实验验证的假设【假设】 | 闭源核心在非 Windows 平台的编译可行性；XAA 着色器跨图形 API 的可移植性；适配器与闭源核心的集成成本 |
| 待 XSR 实现后决定【待定】 | 能力协议最终字段集（Depth/Motion/历史帧的确切格式与约定）；RenderInfo 最终结构；Adapter SDK 的最终 API |

**下一步行动（最优先 3–5 项）**：

1. **完成 Phase A 审计落地**：把 §20 的 Windows 专用依赖清单细化为逐文件、逐符号的审计表（含 `OpenCLBackend` QPC、`CPUBackend` DIB、诊断钩子的处置方案），作为 S6 前的输入。
2. **起草最小公开接口清单 v0（仅文档）**：基于 S4 已有的句柄契约，列出候选公开接口（窗口/上下文/呈现/能力查询/错误处理）及其版本化与生命周期规则草案——不动源码。
3. **建立"平台 × 图形 API"能力矩阵文档**：Windows + OpenGL(WGL)/OpenCL/CPU 标为已验证（附回归证据），其余全部标为未支持，作为 Phase E 的基线。
4. **Phase C 模拟核心方案评估（仅文档）**：评估适配器测试宿主的最小形态与成本，确认"模拟通过 ≠ 真实集成"的边界表述。
5. **XSR 前置研究任务清单**：记录 XSR 所需数据类别的评估问题（不固化接口），供 Phase F 启动时使用。

**本次更新声明**：本次仅更新本规划文档；未修改任何 C/C++ 源码、构建配置、许可证或现有接口；未实现任何新平台支持；未实现任何 XSR 算法。
