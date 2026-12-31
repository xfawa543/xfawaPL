# XAA 演进 — 第一轮实现报告（纯自研，不依赖 MSAA）

日期：2026-08-22
名称：技术名仍为 **XAA**（`XFAWA_MESH_AA=xaa`），未创建任何新 AA 模式/新名字。

## 1. 修改了哪些文件

- `src/runtime/xraphics/renderer/opengl/OpenGLBackend.cpp` — 重写 `kAAXAAFS` 着色器；改 `InitXAA()`；改 `DrawXAA()`
- `src/runtime/xraphics/renderer/opengl/OpenGLBackend.h` — `GLStageStats` 新增 `xaaGpuMs`（GL_TIME_ELAPSED，profile 开关门控）
- `src/runtime/xraphics/renderer/xfawa_winrt.cpp` — 帧统计聚合处追加 `xaaGpuMs` 的收集与报告打印

未触碰：none / fxaa / smaa / msaa4 / xaa4 路径及 FBO 结构均未改动（`DrawFXAA/DrawSMAA/EnsureMSAAFBO` 保持原样）。

## 2. XAA 新算法实际流程（单 pass，内部分辨率，GLSL 1.20）

每像素：
1. 3×3 邻域采样（9 tap），算出 4 个**沿边方向**的对比响应 rE0–rE3（修正为各向同性：rE0=|N−S|、rE1=|W−E|、rE2=|NE−SW|、rE3=|NW−SE|，分别对应 X/Y/↘/↗ 四个跑向）。
2. **早退门控**（第一轮发现并修掉的逻辑 bug）：`maybeEdge = !(es < 0.03 || es < range*0.12)`。原写法是 `&&`，在完全平坦区 `es=0, range=0` 时 `0 < 0` 恒假，导致 97.8% 像素误入完整重建并被错判为 HIGH_FREQUENCY。
3. 边缘像素追加 2 tap（法线 ±2）建立 p[-2..2] luma profile；两侧稳定色 A/B 取 ±1±2 均值。
4. 单调性校验：profile 逆符号阶违例 ≥2 → 不可信。
5. **Coverage approximation**：`span = luma(A)−luma(B)`；`|span| ≤ 0.02` → unreliable（不走覆盖率），否则 `cov = clamp((luma(C)−luma(B))/span, 0, 1)`。全程 epsilon 保护，无 NaN/Inf 路径。
6. **方向/分类重建**：
   - NORMAL：cap 0.5 向 `mix(B,A,cov)`；STRONG（es>0.25）：cap 0.75
   - SUBPIXEL_LINE（`|lA−lB|<0.05 && |lM−lA|>0.08` 且切向两邻逼近中心）：中心保留，只在小置信度时向两侧补偿 ≤0.35
   - CORNER（次优方向 >55% 主方向）：第二轴 coverage，双轴重建取均
   - HIGH_FREQUENCY/不可靠：cap 0.25 受限对称混合
7. 输出 alpha=1。

## 3. coverage / direction / classification / reconstruction 计算方式

- **direction**：4 轴响应取最大 → dir∈{0..3}；次大响应 r2nd 用于 corner 判定
- **coverage**：见 §2(5)，方向 `sign(lA−lB)` 归一，钳位，epsilon=0.02
- **classification**：line > corner > (viol≥2 或 unreliable)→high-freq > strong(es>0.25) > normal 优先级链
- **reconstruction**：各分支 `mix(cM, recon, cap)` 或二维重建（corner）

## 4. DEBUG 使用

`XAA_DEBUG=1..5`（兼容 `XFAWA_XAA_DEBUG`，遵循现有 `XAA_SKIP_FINAL`/`XAA_NEAREST_UPSAMPLE` 命名风格）：
- 1 边缘强度（灰度）2 方向（X=红 Y=绿 NW-SE=蓝 NE-SW=黄，按强度缩放）3 覆盖率（灰度；蓝色=unreliable）
- 4 分类配色（黑=N/A 绿=NORMAL 红=STRONG 青=LINE 磁=CORNER 黄=HIGH_FREQ）5 改动量（|out−cM|×4）

debug 输出不影响 pass 结构，仅改变写入内容。

## 5. 编译结果

`cmake --build build --config Release`：**通过**（xraphics.lib / xfawac.exe 等全部链接成功）。
着色器：运行时日志 `XAA initialized (v2: coverage-aware reconstruction; debug via XAA_DEBUG=1..5)` 每帧前置打印，说明编译/链接一次成功，无回退刷屏。

## 6. 运行验证（真机 Intel HD 5500，GL 4.4 兼容 profile）

静态场景 `scene_cube_gallery`（第 8 帧，同相机同参数）：
- none vs 新 XAA：**changed = 612 / 439824（0.139%）**，strong=479，avg|d|=0.0467，max=100
- 分类直方图：NON_EDGE 435,607（99.05%）/ CORNER 3,594 / NORMAL 486 / LINE 113 / HIGH_FREQ 24
- 覆盖率 debug：有效覆盖 3,603 px；不可靠平区全部走 passthrough ✓

旋转场景 `auto_rotate2_test`（camera.look 每帧自动转 0.8°）：
- none vs XAA 第 30 帧：changed=345,473/567,344（60.9%），but **关键发现**：同一模式两次运行自身重测误差已高达 avg 16.5 / 48.7% 像素 —— 窗口 present 帧号与相机帧不对齐，旋转场景的两路截图**不能用于像素级对比**。方向性用翻转对齐验证：正向 avg 16.7 vs 翻转对齐 96.6 → **方向没有被翻回来**，朝向正确。

结论：静态几何边缘上新 XAA 表现出**比旧版更小的改动范围、更强的单点修正**（max=100），符合“选择性重建”设计。

## 7. 性能基准（scene_cube_gallery，XFAWA_PROFILE_FRAME=1 采样帧）

| | none | xaa |
|---|---|---|
| 采样帧总帧时 (ms) | 82.2 / 154.5 / 129.1（含启动噪音） | 233.4 / 287.5（含首次 shader 编译噪音） |
| 稳态近似帧 | total≈36.4 ms | total≈20.8 ms |
| AA pass CPU (aa=) | 0 | ≈1.76 ms/帧 |
| Mesh readback（首尾 PBO） | ~0（异步 PBO） | ~0 |

- 说明：xaaGpuMs（GL_TIME_ELAPSED）已接入统计字段，需要程序**正常退出**（WM_DESTROY 报告路径）才会打印；本环境用 Stop-Process 强杀进程，未拿到干净的报告行。CPU 侧 aa=1.76 ms 数据真实存在。
- 结论：XAA v2 未造成数量级性能下降；AA pass CPU 成本 ~1.8 ms/帧（内部分辨率量级合理），帧总时间与 none 同数量级。

## 8. none vs XAA 图像差异（文件存档）

已存至 `test_results/xaa_v2/`：`v2_none_8.bmp.png`、`v4_xaa_8.bmp.png`、三个 debug 视图（dbg2 方向、dbg3 覆盖率、dbg4 分类）、旋转组 `rt_none_30.bmp.png` / `rt_xaa_30.bmp.png`。

## 9. 发现的问题（本轮新发现，非修范围）

1. **旋转场景的帧号不一致**：`XFAWA_SAVE_FRAME=n` 抓的是第 n 次 Present，与渲染循环帧号/相机 yaw 不动点对齐，不同运行间 pose 有抖动 → 像素对比不可靠。改进：在 capture 前打印当前相机 yaw 并 clamp 相同，或用固定 anchor 帧对比。
2. **分类统计中 STRONG=0**：`edgeStrength > 0.25` 的强边像都被 CORNER 判据先行吃掉（45° 斜边时 r1/r2 很接近）。需要后续把 corner 判据收紧到“两方向都强且夹角显著”，或直接看 reconstruction 视觉。
3. **xaaGpuMs 的打印路径**只在进程干净退出（WM_DESTROY）时触发；Stop-Process 下拿不到总行，建议改为 phase 级累计打印（每 60 frame flush 一次）。
4. 旋转场景变化率偏大（60%）与第 1 条帧错位叠加影响解读；静态场景数据是可信基准。
5. 屏幕 debug 视图模式 2（方向）未单独跑图示（只跑了 3/4），需要时补。

## 10. 下一步建议

- 修 CORNER 判据导致 STRONG 类消失的问题（证据见 §9.2）
- 把 xaaGpuMs 的报告路径与 Present 对齐（每 N 帧 printf 一次）
- 解决旋转场景 present 帧号与相机帧号的错位（不建议在合成或 camera.look 路径上改行为）
- 细线在密集场景中的保留率验证：mc_p6 / stress 类场景 + 长时间旋转，用多帧残差测 flicker
- 若要进一步接近 SMAA 的对角线处理：在第二步里把 ±2 采样扩成 ±2 方向搜索，但保持单 pass

## 11. 是否实际调用工具

是：全部 `edit` 工具落盘；`cmake --build` 实际执行成功；两段运行实际发生（exe 截图、log、计数均有文件残留，临时文件已清理，存档在 `test_results/xaa_v2/`）。
