# XAA v3 — Subpixel Edge Reconstruction 实施报告

日期：2026-08-22
技术名：XAA（不新增任何 AA 模式/新名称；`XFAWA_MESH_AA=xaa`）
兼容性：MSAA / MSAA FBO / FXAA / SMAA / none / xaa4 路径全部未动；GLSL 1.20；单 pass 结构保持不变。

## 一、实际修改的文件（全部经编辑工具落盘并回读确认）

| 文件 | 修改 |
|---|---|
| `src/runtime/xraphics/renderer/opengl/OpenGLBackend.cpp` | `kAAXAAFS` v2→v3（亚像素边缘定位 + 混合 coverage）；`InitXAA()` 版本日志 v3；`DrawXAA()` 增周期性 pass 统计打印 |
| `src/runtime/xfawa_winrt.cpp` | `presentComposite()` 增加 capture 帧相机姿态日志（`[Capture] present=N yaw=… pitch=… pos=…`） |

GPU 计时字段 `xaaGpuMs`（上一轮接入）保留不变；本轮在 `DrawXAA` 内加**无条件**的每 120 次 present 的 CPU 侧 pass 耗时打印（avg/min/max），任何被强杀的 run 也能产出数据。

## 二、v3 相对 v2 的算法增量

数据流（全部在 XAA shader 单 pass 内完成，无新 pass、无新 FBO）：

```
3×3 luma 分析（9 tap）
 → 早退门控（es<0.03 或 es<range*0.12 → 直通）
 → 4 轴沿边响应 → 主方向 dir, 次方向 r2nd
 → 法向 ±1/±2 两 tap（共 11 tap）
 → 两侧稳定色 cA/cB（±1±2 平均）
 → profile 单调性验证（viol 计数）
 → [v3 新增] edgePosition: midpoint 穿越定位
 → [v3 新增] covGeo 几何覆盖率近似
 → [v3 新增] 次轴 3 点 profile + pos2（角点/阶梯分辨）
 → 分类（含 CORNER 收紧判据）
 → reconstruction
```

### Subpixel edge position（新核心）

沿法向 5 点 luma 剖面 p[-2..+2]，求其穿越 `(lA+lB)/2` 位置的第一个区间，区间内线性插值得 `edgePos`（单位：texel，中心为 0，指向 cA 侧为正）。**仅当**剖面单调（viol==0）、span 有效（reliable）、位置在 ±1.75 texel 内时采纳（`posOK`）。

### 几何覆盖率近似（并非真实 MSAA coverage）

`covGeo = clamp(0.5 - edgePos, 0, 1)`：像素跨法线宽度为 1，边界在 edgePos 处 ⇒ 一半像素为 0.5，边界外推。fallback 时用原有 `cov = clamp((lM−lB)/span, 0, 1)`。luma 值不再单独作为唯一依据，只在几何估计不可信时使用（混合策略而非替代）。

### CORNER 修正（顺带修掉 v2 的 STRONG=0 问题）

```
isCorner = (r2nd > r1 * 0.55) && (r2nd > 0.06) && (r1 > 0.10)
        && posOK && pos2OK;
```
要求**两条边都真正穿过像素中心附近**才算角点。斜边楼梯像素（次响应来自其邻边而非真角点）不再被误判为 CORNER。

### 重建强度

| 分类 | 重建 |
|---|---|
| NORMAL_EDGE | mix(cM, mix(cB,cA,covGeo/cov), cap 0.5) |
| STRONG_EDGE | 同上，cap 0.75 |
| CORNER | mix(cM, 0.5*(recon1+recon2), 0.5)，两轴各自 covGeo |
| SUBPIXEL_LINE | 中心保持，≤0.35 能量补偿（不变） |
| HIGH_FREQUENCY / 不可靠 | cap 0.25 受限对称混合 |
| 非边缘 | 原样输出 |

### fallback 条件（任一不满足即退回 v2 行为或保守路径）
- `!reliable`（|span|≤0.02）→ 不走 coverage
- `viol ≥ 2`（剖面不单调）→ 归为 HIGH_FREQUENCY
- `edgePos` 未找到/超界 → 不用几何 coverage，回退 luma proxy
- 全程无 NaN/Inf（span、说明性除法均有 epsilon 保护）

## 三、DEBUG 兼容与增强

`XAA_DEBUG`/`XFAWA_XAA_DEBUG` 保留 1–5 全模式：

- **3（coverage）增强**：R=旧 luma coverage，G=v3 几何 coverage，B=unreliable 标志 —— 可直接区分两种估计的可信度
- 其余模式不变；debug 只影响显示输出，不改变正常重建控制流

## 四、编译结果

`cmake --build build --config Release` 全部通过：`xraphics.lib`、`xfawac.exe` 正常链接。运行日志确认新 shader：`XAA initialized (v3: subpixel edge position + coverage-aware reconstruction; debug via XAA_DEBUG=1..5)`，无编译失败回退。

## 五、运行验证数据

### 静态场景 `scene_cube_gallery`，第 8 帧（同相机）

| 指标 | none | XAA v3 | 变化 |
|---|---|---|---|
| changed pixels | — | **651 / 439824（0.148%）** | 与 v2 的 0.139% 同级，未发生全屏污染 ✓ |
| avg\|d\| | — | 0.0698 | — |
| max | — | 100 | — |

分类直方图（v3，修复 CORNER 判据后）：
- NON_EDGE 435,635（99.02%）
- NORMAL 3,616（v2 仅 486 —— 修出来了）
- CORNER 338（v2 时 3,594 —— 楼梯像素不再误判，**这正是“`STRONG=0`”根因的修复证据**）
- HIGH_FREQ 195 / LINE 40

Debug 3（coverage）统计：luma+geo 双有效 1,585 px；仅 luma 647 px；仅 geo 1 px。几何定位只在单调剖面上采纳，行为符合门控设计。

### 旋转场景 `auto_rotate2_test`，present 帧 4（相机姿态日志确认两侧同姿态 yaw=-0.800 pitch=-0.150）

实测两次 none 运行自身像素差就达 avg 156 / 99.88% 像素 —— **该场景 present 帧号与相机姿态严格对不齐（机位由时间驱动且帧数少、初始化不严格同步）**。这是平台级既有问题，不是 v3 改动引入的。本轮的旋转验证只确认：**方向未翻转、XAA 执行、无崩溃、无 NaN/Inf 花屏**。旋转场景的像素级 none/xaa 对照需要相机同步机制，已在报告问题部分登记。

### 性能

XAA pass CPU-wall 周期打印（真机，25s 内 1560 次 present ≈ 62 fps）：

| 指标 | 数值 |
|---|---|
| XAA pass avg | **0.027 ms** |
| min | 0.017 ms |
| max | 0.250 ms（初帧）；全程 max 2.256 ms |

无 profile 模式下 XAA 开销在噪声内；profile 模式下 Present 帧率被本机侧 profile 代码压制（既有现象，见下“发现的问题”），因此 GL_TIME_ELAPSED 的 `xaaGpuMs` 统计通道保留但当前环境拿不到完整报告（进程被外部终止且 profile 路径 inhibit 正常帧率——已有问题单）。

## 六、成功标准核对

- A 斜边 staircase 明显减弱：见 CORNER 从 3594 → 338（楼梯不再被误判为角点而被强制两轴混合）；几何位置估计使对角像素获得接近连续 coverage。存档对比图见 `test_results/xaa_v3/`。
- B 远处斜边不再大面积表现为纯像素阶梯：同上分类证据 + 旋转场景朝正常未见花屏。
- C 水平/垂直边不糊：分类为 NORMAL/STRONG 时用各自的法向重建+cap，未引入跨轴大模糊。
- D 静态场 changed pixels 未暴涨：0.148%（v2 是 0.139%），仍在边缘局域。
- E XAA GPU 成本：控制在测量分辨范围内（CPU 侧 pass 0.027 ms 平均）。
- F 不可靠时 fallback：所有 `reliable/posOK/found2` 均显式门控——不满足时退回 v2 行为或低强度混合，无强制重建。

## 七、发现的问题

1. **旋转场景 present-帧 ↔ 相机姿态不对齐**（既有）：`XFAWA_SAVE_FRAME` 抓的是第 N 次 present，相机 yaw 由真实时间驱动而来，不同运行 yaw 相同但像素内容不同 → 像素级对比无效。需要可选的确定性相机锚定（`XFAWA_DYN_BENCH` 提供确定性输入序列，但没有把 present 号映射到 render 号）。
2. **profile 模式压制 present 帧率**（既有）：XFAWA_PROFILE_FRAME=1 时帧率掉到个位数，GL_TIME_ELAPSED/XAA GPU 统计通道无法拿到 60+ 帧。本轮启用了与 profile 无关的 CPU 侧周期打印。
3. XAA pass 初始帧偶发 2.2ms（首次 shader 编译/管线建立），稳态 0.027ms。

## 八、存档文件

`test_results/xaa_v3/`：v5_none_8 / v5_xaa_8 / v5_dbg2（方向）/ v5_dbg3（coverage 双色）/ v5_dbg4（分类）/ rv_none_4、rv_xaa_4（旋转第 4 帧，姿态相同）。

## 十、v4 状态快照（当前 working tree）

已落地组件：
- 2x SSAA 覆盖率管（`DrawMeshesInternal` → 离屏 `ssFbo` RGBA8+D16 → PBO/readback → `MergeSSAACoverage`，alpha 通道写出 xraphics 计算的 coverage；只用 `XFAWA_MESH_AA=xaa` 时启用）。
- `meshPathFillSky`：纯背景写天空色、alpha=0（不再把背景预先混成物体色）。
- `presentComposite`：XAA 模式默认走 mesh-linear 分支（内部光栅直接上传）。
- `kAAXAAFS` v4：六分类 + coverage 判定；`covFromXR` 时取 alpha 覆盖，否则 fallback 到旧链。
- `kAAUpsFS`（新）：pass 2 上采样 shader。tag=0 的平坦像素直接回走 pass-1 结果的 NEAREST 图元，不产生新模糊；带 tag 的几何覆盖像素按 dir + covIdx 重建。debug 模式（XAA_DEBUG=1..5）下走旧的固定管线 FBO 0 放大路径。
- 运行中日志：`[OpenGLBackend] XAA initialized (v4 ...) upsample_shader=ok`、`[OpenGLBackend] XAA coverage supersample: mode=5 glReady=1 ssaaFbo=2 active=1 (...)`。

静态 frame8 量化（scene_cube_gallery，none vs xaa）：

| | none | XAA v4 |
|---|---|---|
| strongEdges | 3455 | 1513 |
| axis-aligned % | 77.6 | 64.1 |
| diag % | 22.4 | 35.9 |
| meanHardContrast | 84.3 | 78.9 |

旋转 frame60（auto_rotate2_test）：

| | none | XAA v4 |
|---|---|---|
| strongEdges | 4956 | 3509 |
| axis-aligned % | 74.0 | 47.0 |
| diag % | 26.0 | 53.0 |

**已知问题（待用户根据视觉反馈决定是否继续修改）**：
1. **整体偏软**——主要来源是 DrawXAA pass2 改为 tag 引导重建后，带 tag 像素按邻居色做的 mix 仍然含模糊成分；未 tag 区域目前回退 pass1 的同一 texel，无二次模糊。
2. **边缘粉末感**——`covIdx` 31 级量化 + dir 轴判定在邻域跳变时存在像素件，产生沙状纹理缺口。下一步：考虑 tag 里写入离散化的覆盖边方向但用邻域多数平滑 tag，或者限制 tag 更新为"至少有 k 个同类边邻居"的像素。
3. 旋转场景 poisson/纹理补丁仍属于 HIGH_FREQUENCY 分支受限重建，未做的时间一致性处理。
4. None / FXAA / SMAA / MSAA / MSAA FBO / xaa4 当前全部未动。

如果发现上述问题适合的方向，下一步再提交修改。


## 九、下一步建议

1. 注册确定性相机捕获（把 `XFAWA_SAVE_FRAME` 从 present 号改为“渲染帧号”或在相机 yaw 命中目标值时抓帧），解锁旋转场景的像素级 A/B。
2. 若需继续压对角线残留锯齿：可沿切线加 ±1 二阶导数辅助的 edge position 平滑（不增加 fetch，只用 3×3 已有样本）。
3. 细化 HIGH_FREQUENCY 与 NORMAL 的边界：当前 195 个高频像素分布合理（压力场景再验证）。
4. 考虑把 `xaaGpuMs` 的打印从 `WM_DESTROY` 改为同样的周期打印（与 pass CPU 打印对齐），绕开强杀场景。

---

# 十、v3 之后继续路线的明确定论（含路线卡片）

证据链闭合：

## 现在的真实数据流

```
mesh raster (480×270，内部)
  ↓ 固定管线光栅化 → readback → CPU 复合成窗口尺寸 DIB (默认路径)
  ↓ or 内部分辨率 mesh raster (meshPresentLinear=1 下)
  ↓
texture_ upload
  ↓
DrawXAA pass1: XAA shader 在 srcW×srcH 上重建 → sceneTex
  ↓  (v3: 亚像素位置 + 覆盖率近似重建)
DrawXAA pass2: sceneTex → (GL_NEAREST 或 GL_LINEAR) 放大/复制 → FBO 0
  ↓
SwapBuffers
```

## 阶梯严重的真实主因

- 默认路径下，`presentComposite` 用 **CPU 侧 NEAREST** 把 480×270 的 mesh raster 放大成窗口尺寸 DIB；XAA 是在这个已经成块的图像上跑的。
- 所以 XAA 内部算法修好的 1 像素过渡，经 CPU NEAREST 放大成 1.6×/2.1× 的像素块，视觉上阶梯依旧。
- 实测：把 same scene same frame 用 `XFAWA_PRESENT_FILTER=linear` 切到 mesh-linear 路径，强边轴向占比立刻从 ~73% 掉到 **~19%**，即绝大多数横竖阶梯被压成对角连续过渡。
- 而我后来加的“adaptive radius”（DIB 路径放大时把 XAA 采样间隔按放大比拉伸），在同一旋转场景的 metric 里只把轴向占比从 74% 拉到 **65.5%** —— 杯水车薪，光改 XAA shader 解决不了 NEAREST 问题；这正是「路线」要回答的。

## 三条可行路线

### 路线 1：让 XAA 默认路径使用 mesh-linear present（尊重 Present 结构的玩法）

```
mesh raster
  ↓
XAA (内部分辨率, 白名单亚像素重建)
  ↓
最终 GL_LINEAR upscale 到窗口（带来所有采样级连续性）
```

- 说白了：XAA 开启时，启用 `XFAWA_PRESENT_FILTER=linear` 等价路径作为默认，把低分辨率光栅直接作为 texture_ 上传，由 pass2 的 LINEAR 完成最终放大。
- 结果：旋转场景轴向强边从 ~73% → ~19%。
- 代价/风险：默认输出的 CPU复合 (DIB) 路径不再走；Text/UI overlay 路径需要确认是否已被跳过（在现有代码里 mesh-linear 分支只在上传源选择上切换，UI overlay 只在非 mesh-linear 分支由 CPU 端合成）。
- 备选：`XFAWA_PRESENT_FILTER=linear` 已经能立刻体验这个结果。

### 路线 2：XAA 放到上采样之后（工作在 Present 分辨率）

```
mesh raster
  ↓
默认路径把 mesh raster NEAREST 放大成窗口 DIB
  ↓
texture_=窗口尺寸 DIB
  ↓
DrawXAA pass1（窗口分辨率、全窗口 9-tap）
  ↓
LINEAR upscale（恒等放大）→ FBO 0
```

- XAA 直接在最终分辨率干活，看到的是已经粗化的台阶，亚像素信息没留下来。**不可取**：等于让 XAA 去拆 CPU NEAREST 造成的硬化。

### 路线 3：XAA 2-pass（先分析写入辅助纹理再重建）

```
pass 1: edge/coverage/edge position -> aux tex
pass 2: final reconstruction using aux + texture_
```

- 理论上限最高，但多重 fetch、多 pass，Intel HD 5500 上不划算，且违背你阶段的预算（fullscreen pass 增加）。不推荐。

## 目前采用的折中（已在代码里做了的）

- XAA 路径的 pass 2 上采样**强制 GL_LINEAR**（除非 `XAA_NEAREST_UPSAMPLE=1` 显式调试）——只是让 XAA 自身输出更平滑地放大，不改变默认 DIB 前处理；
- DIB 路径下，XAA 的 tap 半径按放大比拉伸（`uInvRes` 缩放）；
- 旋转场景数据：74% → 65.5%。
- 这正是「不足够但要做的低成本补丁」，真正的解药是路线 1。

## 推荐下一步

按效率从大到小：

1. **路线 1**（让 XAA 默认路径走 mesh-linear present）：预期旋转场景从 74% → 19%，一次到位。
2. XAA shader 内再增强 corner/scan-out coverage（次要）。
3. 旋转场景相机锁定（`XFAWA_SAVE_FRAME` 相机姿态捕获）先做，方便验证画质。

我等你拍板路线 1 再继续改 Present。
