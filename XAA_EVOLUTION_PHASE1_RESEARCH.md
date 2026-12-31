# XAA 下一代演进 — 第一阶段研究报告

日期：2026-08-22
项目：xraphics / OpenGL 后端 / XAA（Xraphics Anti-Aliasing）
范围：仅研究，未修改任何源码。以下结论全部出自 `src/runtime/xraphics/renderer/opengl/OpenGLBackend.{h,cpp}`、`src/runtime/xfawa_winrt.cpp` 原文与真机运行日志（Intel HD Graphics 5500, GL 4.4.0 - Build 20.19.15.5126）。

---

## 0. 命名与约束确认

- 项目/库名：xraphics；抗锯齿技术名：XAA（不带 M；不创建 XMAA / XAA2 或任何新名称）
- 现有模式 `none / fxaa / smaa / msaa4 / xaa / xaa4` 全部保留；环境变量 `XFAWA_MESH_AA` 语义不变
- 目标硬件硬约束：Intel HD Graphics 5500（以少 pass、少 fetch、无 compute 为原则）

---

## 1. 当前真实渲染管线（mesh 路径，源码级）

```
xfawa_winrt::meshPathRenderFrame()
 └─ OpenGLBackend::RenderMeshes() → DrawMeshesInternal()   [cpp:494/500]
     ├─ w,h = 内部分辨率（view.overrideW/H，XFAWA_MESH_RES 决定，如 480×270）
     ├─ MSAA 分支（仅 MSAA2/MSAA4/XAA4）：
     │     EnsureMSAAFBO() → 绑 msFbo → 固定管线(glVertexPointer/glDrawElements + 光照)绘制
     │     → glBlitFramebuffer 解算 → resolveFbo / resolveTex
     ├─ noneBlitResolve_ 分支（默认开启，非 MSAA 模式也走）：FBO0 → blit → resolveFbo
     └─ glReadPixels(resolveFbo, GL_BGRA_EXT) →
         异步 PBO 双缓冲（默认）或同步读回 → meshPixels_（CPU 内存）
 meshPathFillSky() 对 g_meshPathPixels 做天空替换（背景 alpha 语义由此而来）
 render 循环：默认路径 CPU 侧把 mesh raster 复合/上采样进窗口尺寸 DIB
 presentComposite()
 └─ g_glBackend.SetPixelSource(pixels,w,h) → Present(dc,0,0,W,H)   [cpp:770]
     ├─ texture_ 上传（glTexImage2D / glTexSubImage2D，GL_BGRA_EXT）
     ├─ AA 分支：FXAA / SMAA(现为 stub) / XAA（含 XAA4）
     │     DrawXAA()：pass1 内部分辨率 → sceneFbo/sceneTex；pass2 上采样 → FBO 0
     ├─ aaDrew==false → 固定管线全屏 quad
     └─ glFlush →（可选截帧）→ SwapBuffers
```

## 2. 关键问题逐条实据回答

**XAA 如何工作**：单 pass 边缘感知方向平滑（`kAAXAAFS` + `DrawXAA()`，cpp:2435）。在**内部分辨率**运行：pass1 采样 `texture_` 写入 `sceneFbo`，pass2 把 `sceneTex` 上采样到 FBO 0。

**XAA 输入 texture**：`texture_` —— CPU 读回的 mesh 光栅经 `Present` 上传的 BGRA8 纹理（内部分辨率或窗口尺寸，取决于 `XFAWA_PRESENT_FILTER` 路径）。

**XAA 执行所在 framebuffer**：自建 `aa_.sceneFbo`（挂 `sceneTex`，RGBA8）；最终 pass 写默认帧缓冲 FBO 0。

**MSAA4 FBO 创建**：`EnsureMSAAFBO()`（cpp:2250）。**两个多重采样 renderbuffer**（不是纹理）：`msColorRb = glRenderbufferStorageMultisample(GL_RGBA8)` + `msDepthRb = (GL_DEPTH_COMPONENT16)`，挂 `msFbo`；samples = min(4, GL_MAX_SAMPLES=8)。

**MSAA sample 数据存在哪**：仅存在于那两个多重采样 renderbuffer 中。**shader 与 CPU 当前都无法逐 sample 访问**。

**resolve 在哪发生**：`DrawMeshesInternal()` 的 `glBlitFramebuffer(msFbo → resolveFbo)`（cpp:688-697），由驱动硬件平均。

**resolve 之后 sample 信息是否丢失**：**完全丢失**，只剩单采样 RGBA8。

**resolve 之前能否获取 sample / coverage**：**当前架构不能**。`LoadAAFunctions()` 只加载 GL 3.0 级 FBO/blit 入口，未加载 `glTexImage2DMultisample`；要暴露 sample 必须改用多重采样**纹理** + GLSL 150 `sampler2DMS` / `texelFetch`。

**SMAA 是否输入 MSAA resolve 后的图**：否。`aaMode_` 是单值互斥 enum，SMAA 分支处理 present 纹理 `texture_`；且 SMAA 当前是 stub（见 §7 既有 bug）。

**XAA / SMAA 能否访问 depth**：**都不能**。深度只在窗口默认深度（16bit）与不可采样的 `msDepthRb` 中；所有 present 侧 FBO 均未挂深度附件。

**normal buffer**：**不存在**。mesh 光栅走固定管线（光照 + COLOR_MATERIAL），无 MRT、无法线输出。

**FBO color / depth format**：颜色全部 `GL_RGBA8`（sceneTex/resolveTex/edgeTex/blendTex/msColorRb）；深度 `GL_DEPTH_COMPONENT16`（msDepthRb）与窗口 16bit。

**当前 OpenGL 实际版本**：4.4.0（Intel HD 5500，Build 20.19.15.5126），旧式 `wglCreateContext` 的**兼容 profile**。

**shader 实际 GLSL 版本**：AA 全家为 `#version 120`（FXAA 用 `FXAA_GLSL_100/120` 兼容宏）。

**HD 5500 可用 / 不可作硬依赖**：
- 可用且已验证：FBO/blit/MRT、uniform bool、GPU timer query（`GL_TIME_ELAPSED`，代码已在用）、多重采样 renderbuffer（maxSamples=8）
- 可用但当前未用、方案需要的新依赖：**多重采样纹理 + `sampler2DMS` + `texelFetch`（GL 3.2 核心）、`gl_FragData` MRT（GL 2.0）**。GLSL 版本可逐 shader 混编（resolve pass 用 150，XAA 主 pass 保持 120）
- 不可作硬依赖：compute shader（GL 4.3+，旧 iGPU/旧驱动不稳）、SSBO、image load/store、bindless、Vulkan 专属特性

## 3. 当前 XAA 的实际能力评估

shader 结构：十字 5-tap（cM/N/S/W/E）检测亮度梯度；边缘时加 ±2 共 7-tap；沿弱梯度方向 4 邻居平均；`blend = clamp(edgeStrength/localRange) * 0.5`；早退 `edgeStrength<0.03 && edgeStrength<localRange*0.12`。

- 真实几何边缘：能软化，但**无 subpixel 信息**——在已 1px 阶梯化的光栅上做受限混合，不可能把楼梯修直
- 高对比斜线：检测可靠（es≈1），但 blend 封顶 0.5，改善中等
- 亚像素细线：**最弱**。对称邻居使梯度相消，单帧空域滤波无时间稳定性 → 闪烁/断裂
- shader / texture / screen-space 边缘：作为普通 post-AA 处理，alpha 启发式用于背景保护
- 高速相机：无 TAA 分量，细结构闪烁；且输入分辨率随 `XFAWA_PRESENT_FILTER` 路径不同，效果不一致
- 最大 GPU 成本：AA pass 1.9–7.2 ms/帧（历史日志）；但全管线真正大头是每帧全窗口 RGBA 的 CPU→GPU 上传（1080p ≈ 8.3MB/帧）
- **最大画质问题**：无任何覆盖信息 → 无法区分"MSAA 已处理好的几何边"（会二次软化、过模糊）与"必须 post-AA 的屏幕空间边"（力度不足、残留锯齿）

## 4. 第三阶段结论：MSAA 信息的可获得性

| 信息 | 现状 | 可行路径 |
|---|---|---|
| sample coverage | resolve 后丢失 | msColorRb → 多重采样纹理；resolve pass 内 `texelFetch` 逐 sample 统计 |
| sample count | 编译期可知 | uniform 传入 |
| sample variance / spread | 丢失 | 同一 resolve pass 内计算 σ/极差写附件 1 |
| resolved color | resolveTex | 由自写 resolve pass 直接产出（替换驱动 blit） |
| neighbor / luma gradient | XAA 已有 | 现成 |
| depth difference | 无 | 可选：depth 一并换多重采样纹理，resolve pass 取 min/max 写入 info alpha |
| normal difference | 完全没有 | 需重写 FFP 光栅为 shader，成本高，**第一轮不做硬依赖** |
| edge direction / XAA edge response | XAA 已有 | 现成 |

**结论：方案所需核心信息在 HD 5500 全部可得，不需要 compute shader；唯一架构改动是 MSAA 附件由 renderbuffer 换成可采样多重采样纹理。**

## 5. 三种候选架构

### 方案 A：MSAA → Resolve → XAA（纯串联）
`Mesh → MSAA4 → 驱动 blit resolve → XAA → Present`
- 现有 `xaa4` 即此结构。**无创新价值，明确说明**：XAA 拿不到任何 MSAA 信息，且会对已平滑边缘二次软化；成本纯叠加。
- 用途：保留为新架构的对照基线。

### 方案 B（推荐）：Sample 感知的选择性 XAA —— 自写 resolve 一次性产出信息
```
Mesh → MSAA Render（附件改为可采样多重采样纹理）
     → P1 Resolve+Info：sampler2DMS 逐 sample 取色
         输出 RT0 = 解析色；RT1 = info（coverage / spread σ / maxRange / flag）
     → P2 XAA Adaptive：输入 resolved + info，按分类决定加权与是否介入
     → P3 上采样 → Present
```
- 相对当前 `xaa`：**fullscreen pass 数净增 0**（shader resolve 替换驱动 blit）
- 新增 fetch：P1 每像素 4 sample；P2 多读 1 张 info 纹理
- 兼容退回：`sampler2DMS` 不可用 → 落回驱动 blit + 无信息 XAA（等价现状 xaa4），由 `uHasInfo` 统一控制

### 方案 C：分类与重建分离（2 个新 pass + depth 辅助）
`MSAA → Resolve+Info → 分类纹理 → 多模板 Adaptive Reconstruction → depth 消歧 → Present`
- 能力最强（可覆盖细线专用重建模板），但多 1 个 fullscreen pass + 1 张分类纹理 + 可选 depth 纹理；HD 5500 的带宽惩罚真实存在
- 作为方案 B 的演进路径保留，第一轮不实施

**选择：方案 B**——达成"XAA 真正消费 MSAA 信息"的最小充分结构，投入产出比最高。

## 6. Edge Classification 设计（方案 B，全部在 P2 内完成，无额外 pass）

info 纹理（RGBA8，内部分辨率）：R=coverage（不同色 sample 占比）、G=spread σ（归一化）、B=depthRange（可选）、A=flag。

1. `coverage≈1 && σ<ε` → 非边缘：直通（由现有早退吸收）
2. `coverage<1 && σ 较大` 且梯度高 → **MSAA 已处理好的几何边**：XAA weight ×0.15（避免二次软化）
3. `coverage≈1` 但 luma 梯度高 → **shader/texture/screen-space 边**（MSAA 无效）：XAA weight = 1（现有行为）
4. `coverage 低（1~2 sample 命中）&& σ 高` 且邻域方向一致 → **MSAA 不足的几何边**：补偿，blend 上限 0.5→0.75，沿边方向扩采样 ±2→±3
5. `σ 高、邻域方向跳动、中心色接近某邻居` → **亚像素细线**：不弃中心，邻居众数色 + mix 0.5 稳定混合，减闪烁/断裂——这是 XAA 相对 MSAA/SMAA 的差异化强项
6. 全部分支基于 info 纹理与现有梯度，零新硬件特性；`uHasInfo=0` 时行为等价当前 XAA

## 7. 排查中发现的既有 bug（按指示仅报告，不修复）

1. **SMAA 模式整体失效**：`InitSMAA()`（cpp:2380）直接 `return false; // SMAA disabled – stub`。`XFAWA_MESH_AA=smaa` 静默落到无 AA 固定管线
2. **FXAA 输出偏暗**：行亮度约为 none 的一半（真机截帧统计实证）；疑为 `kAAFXAAFS` 自身的色彩处理路径问题，与 FBO 朝向无关
3. **默认行为与设计注释相反**：注释称 unset/none 保持 pre-AA 逐字节一致，但 `Init()`（cpp:246-250）在 env 未设置时**把 aaMode_ 默认改为 AA_XAA**（标注 "for debugging"）
4. `xaa4` 语义：当前 = MSAA4 光栅 + resolve + XAA post，即"方案 A"已存在（可作对照组）
5. `kAAXAAFS` 中 `clampedUV` / `clamped` / `blackNeighbour` 计算后未使用（无害）

## 8. 方案 B 落地的 Pass / FBO / 纹理 / shader 明细

| Pass | 输入 | 输出 | FBO / 纹理 / 格式 | fetch/px | 说明 |
|---|---|---|---|---|---|
| Mesh Render | mesh VBO | msTexColor(4×) (+ 可选 msTexDepth 4×) | msFbo（附件由 renderbuffer 改多重采样纹理，RGBA8×4 + DEPTH16×4） | — | 绘制代码不变，仅附件类型变化 |
| P1 Resolve+Info | MS color texture | RT0 resolved RGBA8 + RT1 info RGBA8 | resolveFbo 升级为 MRT（gl_FragData[2]） | 4（+可选 depth 0~4） | 替换驱动 blit；`#version 150` / sampler2DMS；仅线性平均 + σ，ALU 轻 |
| P2 XAA Adaptive | resolvedTex + infoTex | sceneTex RGBA8 | sceneFbo | 5~9 + 1 | 主 shader 维持 `#version 120`；全部分类逻辑在此 |
| P3 Upscale | sceneTex | FBO 0 窗口尺寸 | 默认帧缓冲 | 1 | 现有 pass 不变 |

净新增成本：MSAA 开启时多写一张内部分辨率 info 纹理（480×270 约 0.5MB）；fullscreen pass 总数不变。480×270 下 P1 ≈ 0.13M px × 4 fetch，毫秒以下级。

## 9. HD 5500 可行性核对

- 新增成本集中在 P1；对 2015 年 iGPU 仍属毫秒以下级
- P2 分类分支 ≤ 20 指令/px，无循环，旧编译器可编
- 严格回避：compute / SSBO / image store / Vulkan-only；唯一新 GL 依赖为 `sampler2DMS + texelFetch`（GL 3.2），带运行时退回路径
- XAA 主 pass 继续 GLSL 1.20，兼容链不断

## 10. 实施后的验收方案（先立规矩）

- GPU timer：复用已有 `GL_TIME_ELAPSED` 通道，为 P1、P2 分别计时
- 对照组：`none / xaa(旧行为等价) / xaa4(纯串联基线) / 新 XAA / msaa4`，同场景同帧
- 指标：Frame Total / Mesh Draw / MSAA Resolve / XAA 各段 / Present Upload / GPU Total / FPS + edge 像素数、avg|d|、高差像素数、edge 区 vs 全屏差异比
- 测试集：静态立方体、高对比斜线、细长几何体、远距离细线、自动旋转场景、高速相机运动（用脚本 `camera.look` 驱动，保证同帧可比）

**第一天结论：推荐实施方案 B（Sample 感知的选择性 XAA）。核心架构改动只有一处：MSAA 附件由 renderbuffer 换成可采样多重采样纹理，并将驱动 blit resolve 换成一个同时输出 resolved 色与 sample info 的自写 pass。**
