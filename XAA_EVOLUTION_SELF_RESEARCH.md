# 纯自研 XAA 演进 — 第一阶段研究报告（不依赖 MSAA）

日期：2026-08-22
项目：xraphics / OpenGL 后端 / XAA（Xraphics Anti-Aliasing）
范围：仅研究，未修改任何源码。结论出自 `OpenGLBackend.{h,cpp}`、`xfawa_winrt.cpp` 原文与真机日志（Intel HD Graphics 5500, GL 4.4.0，GLSL 1.20 既有 AA 链）。

---

## 0. 纪律与命名

- 名称唯一：XAA（不带 M；不创建 XMAA / XAA2 / 任何新名称）
- 现有模式 `none / fxaa / smaa / msaa4 / xaa / xaa4` 全部保留，`XFAWA_MESH_AA` 语义不变
- 本轮不依赖 MSAA：不读 sample、不改 MSAA 附件结构、不做串联

## 1. 当前管线与 XAA 真实数据流（源码实据）

```
DrawMeshesInternal()                     [OpenGLBackend.cpp:500]
  内部分辨率 (w,h)（XFAWA_MESH_RES 档位，如 480×270）
  Pass G: 固定管线光栅化（VA/VBO + glDrawElements + FFP 光照）
     · XAA / none → 画 FBO 0（再 noneBlitResolve blit 到 resolveFbo）
     · MSAA2/4/XAA4 → 画 msFbo（GL_RGBA8 + DEPTH_COMPONENT16 多重采样
       renderbuffer），再 glBlitFramebuffer resolve → resolveFbo/resolveTex
  glReadPixels(resolveFbo, GL_BGRA_EXT)（异步双 PBO，GetMeshPixels 1236）→ meshPixels_
meshPathFillSky() 天空替换 → g_meshPathPixels
presentComposite()
  SetPixelSource(pixels,w,h) → Present(dc,0,0,W,H)   [cpp:770]
    ① texture_ 上传（glTexImage2D/SubImage2D，GL_BGRA_EXT，NEAREST）
    ② XAA：InitXAA()（失败一次性缓存）→ DrawXAA(destW,destH)
        pass1: texture_ →（XAA shader, sw×sh=内部分辨率）→ aa_.sceneFbo/sceneTex (RGBA8, NEAREST)
        pass2: sceneTex →（固定管线, linearFilter_）→ FBO 0（窗口 W×H）
    ③ aaDrew==false → 固定管线原图 quad
    glFlush →（可选截帧）→ SwapBuffers
```

- AA 模式：`XFAWA_MESH_AA`（none/fxaa/msaa2/msaa4/smaa/xaa/xaa4），enum 互斥
- Profiler：`aaPassMs`（QPC CPU wall，Present 侧）；mesh 侧 upload/draw/readback 用 `GL_TIME_ELAPSED` GPU timer，通道现成可复用

## 2. 纯自研 XAA 的信息边界（诚实声明）

单采样光栅后，XAA 的唯一输入是 `texture_`（RGBA8，内部分辨率）。以下**不可得**，不做假设：真实三角覆盖率 / sample mask / 亚像素位置 / depth / normal。所有 coverage 必须由颜色场反推，是 **coverage approximation**。

可从单采样图推断的信息：

| 信息 | 推断方法 | tap 数 |
|---|---|---|
| 边缘存在性 | 十字 / 对角 luma 梯度 | 5–9 |
| 边缘方向（8 向） | ∇x/∇y/∇+45°/∇−45° 响应比较 | 9（3×3 luma） |
| 亚像素边缘位置 | 沿法线 luma 剖面的中线交点 frac | 法线 3–5（复用） |
| 近似覆盖率 | 对侧色 A、本侧色 B、中心 C：cov ≈ (luma(C)−luma(B))/(luma(A)−luma(B))，钳 [0,1] | 复用 |
| 细线 | A≈A'（对两侧同构）且 C 偏离 | 沿两轴各 3（复用） |
| Corner | 单一方向模型残差大 | 3×3 复用 |
| 高频/纹理边 | ±1 环与 ±2 环方向投票翻转 | ≤13 |

**XAA 与 FXAA/SMAA 的本体区别**：FXAA 只做 luma 差 + 1D 搜索混合；SMAA 走 luma 边图 → 面积表；本 XAA 的核心是**两端颜色回归 + 亚像素剖面定位 + 覆盖率解析重建**：解出两侧色 A/B，由 (C−B)/(A−B) 得覆盖率，输出 `mix(B, A, cov)`。楼梯在理论上可以被真正“修直”，而非仅仅模糊。

## 3. Edge Analysis — 3 种方案

- **E1 十字梯度（现状）**：5 tap，仅 H/V，无对角、无亚像素定位
- **E2 3×3 luma 梯度**：9 tap，∇x/∇y/∇+45°/∇−45°，最大响应对定 8 向
- **E3 双半径方向投票**：E2 在 ±1 与 ±2 环各算一次（≤13 tap）；方向一致→区域边；方向翻转→高频/纹理；幅值随半径异常衰减→细线

推荐 **E3**（同时产出 §7 分类器所需的方向一致性信号），简化档 E2 可选。

## 4. Coverage Estimation（近似，明确不等同 MSAA coverage）

```
剖面 p[-2..2]（沿检出法线 n̂，luma/RGB）
A = n̂ 正侧饱和端颜色；B = n̂ 负侧饱和端颜色
|luma(A)−luma(B)| < ε → 非边缘，直通
else:
  cov  = clamp((luma(C)−luma(B))/(luma(A)−luma(B)), 0, 1)
  frac = 中线交点（亚像素位置）
  方向量化为 0/.25/.5/.75/1 仅作分类标签；重建用连续 cov
```

细线特例：A≈B 且 C 偏离 → `cov_line ≈ |luma(C)−luma(A)| / span`；方向投票抖动 >45° 时**衰减的是混合量而非中心色**（保线优先）。

## 5. Directional Reconstruction（不做均值模糊）

- 区域边：`mix(B, A, cov)` 解析重建（无 blur）
- 5 档方向模板：H / V / diagonal± / shallow(≈22.5°) / steep(≈67.5°)，±1/±2 切向采样
- 纹理/高频：沿边切线 3 tap 约束混合，cap 0.25（防糊）
- Corner：按 (cov_x, cov_y) 二维重建，取交

## 6. Subpixel / 细线重建（XAA 最大差异点）

1. 先判定“线是线”：A≈B 双侧同构 + 切向 ±1 同色延续
2. **绝不做跨法线平均**（防变粗/消失）
3. 输出 = 中心 C 保持；cov_line 控制与切向邻居的小幅能量补偿（≤0.35）
4. 方向不稳定 → 只衰减混合量，中心不动（可少量不平滑，不可丢线）

## 7. Edge Classification（自研）

| 类别 | 判据（E3 信号） | 重建强度 |
|---|---|---|
| 非边缘 | grad < 阈值 | 直通（成本≈0） |
| 普通几何边 | 方向 8 向稳定、剖面单调 | 中（cap 0.5） |
| 强几何边 | 高对比 + 剖面陡 | 高（cap 0.75，解析重建） |
| 亚像素细线 | A≈B 双侧同构 | coverage 通道（≤0.35） |
| Corner | 方向模型残差大 | 二维重建 |
| 纹理/高频边 | 双半径方向投票翻转 | ≤0.25 切向约束 |
| shader/屏幕空间边 | 剖面平稳、多尺度同现 | 标准方向重建 |

## 8. 三种架构比较

| | A：检测→重建 | B：分析→覆盖率→方向重建 | C：分类→覆盖率→自适应重建 |
|---|---|---|---|
| 内部分辨率 fullscreen pass | 1 | 1 | 1（分类与重建合并）+1 upscale |
| tap/px（边缘像素） | 5 | 9–13 | 9–13 + 分类 ALU |
| shader 复杂度 | 低 | 中 | 中高 |
| 画质上限 | ≈FXAA 级 | 楼梯可解析式修直 | 完整（角点/细线专道） |
| 实现难度 | 低 | 中 | 中 |
| 风险 | 低 | 中 | 分类错误传导至重建，需 debug 可视化配套 |

**选择：以 B 为主体，把 C 的分类表吸收为 pass 内的加权分支（不独立成 pass）。**

## 9. 最终推荐 Pass / 纹理 / shader 设计

| Pass | 输入 | 输出 | FBO / 纹理 | fetch/px | GLSL |
|---|---|---|---|---|---|
| Mesh Render + readback + upload（不变） | — | texture_（内部 res） | — | — | — |
| **P1 Edge Analysis + Coverage + Adaptive Reconstruction（合并单 pass）** | texture_（NEAREST） | sceneTex RGBA8 | sceneFbo（不变） | 边缘 ≤13，非边缘早退 5 | 1.20 |
| P2 Upscale → FBO 0 | sceneTex | 屏幕 | 默认帧缓冲 | 1 | 不变 |

- 整轮新增 fullscreen pass 数 = 0；中间纹理数与现 XAA 一致（仅 sceneTex）
- MSAA 结构零触碰；`xaa` = 纯单采样自研算法；`xaa4` 维持现状（MSAA→resolve→新 XAA）
- GLSL 1.20 实现注意：无 `texelFetch`，邻域用 uv+offset；分支尽量转 `step/mix` 仲裁（兼容旧驱动）

## 10. 测试与调参纪律（预登记）

- 对照：none / xaa(现行实现基线) / xaa4 / msaa4（新实现仍名 XAA，env=`xaa`）
- 场景：静态立方体、高对比斜线、细长几何、远距细线、Corner、自动旋转、高速运动
- 指标：edge pixel count / avg|d| / 高差像素数 / edge 区差异 / 细线保留率 / 旋转闪烁（多帧残差）
- 调参纪律：先用日志 + shader compile log + 逐像素 + GPU timer 定位问题环节（检测/方向/覆盖率/重建/UV/FBO 朝向/filter），再动参数——禁止无证据调阈值

## 11. 既有 bug（仅报告，不修）

1. SMAA 整体 stub（`InitSMAA()` 直接 false；shader 源码在 `#if 0` 块中）
2. FXAA 输出偏暗（真机截帧统计实证）
3. env 未设时 `Init()` 默认强制 AA_XAA（与注释"保持逐字节一致"矛盾）
4. `xaa4` 实际为 MSAA4→resolve→XAA 的纯串联
5. `kAAXAAFS` 中 `clampedUV / clamped / blackNeighbour` 为死代码

---

研究完成。待确认「Architecture B + §9 合并单 pass」设计后进入实现阶段。
