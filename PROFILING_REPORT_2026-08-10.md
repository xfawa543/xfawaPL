# Xraphics Mesh 路径性能剖析报告 (2026-08-10)

本报告只做**非优化型插桩与测量**：不改变任何算法、线程模型、去重容器、分块结构、GPU 上传逻辑，也不做 Minecraft 专项优化。目标是把 `XFAWA_MESH=1` 主路径（chunked DC 提取 → GL 栅格化）的每一段成本、调用计数、规模关系与"首次 vs 重复生成"行为量化出来，为下一轮优化决策提供依据。

---

## 1. 环境与方法

- 构建：MSVC + LLVM CMake，`cmake --build build --config Release --target xraphics`，复制 `build/Release/internal/xraphics.lib` → `internal/xraphics.lib`，场景用 `build/Release/xfawac.exe` 重新编译（链接新 lib）。
- 运行方式：`XFAWA_MESH=1 XFAWA_PROFILE_EXTRACT=1 XFAWA_BENCH_FRAMES=8`（8 帧后自动退出，退出码 0）。每场景 ≥3 次运行，记录 min/avg/max。帧 1 包含首次提取，其余为稳态渲染帧。
- 硬件：4 逻辑核心（`hardware_concurrency()`=4）→ 提取线程池 4 worker。
- 插桩点（全部观测性，无逻辑改动）：
  - `src/runtime/xfawa_winrt.cpp` `meshPathExtractModel`：新增提取运行序号（`#1 (FIRST)` / `#N (RE-EXTRACT)`）、规模信息（world bounds、chunk grid、jobs/workers）、每 worker 的 chunk 局部场构建耗时 `chunkFieldMs`（`meshPathBuildChunkField` 的 QueryCell+sort/unique+拷贝 + `PrepareCull`，原仅在总墙钟内不可见）。
  - `src/runtime/xraphics/surface/SurfaceExtractor.h` `ExtractProfile`：新增 `chunkFieldMs` 字段（复用既有 `buildFieldMs/cellVertexMs/topologyMs/orientMs/dedupMs` + 计数器）。
  - 既有 `XRProfiler`（`g_frameProfile`/`g_profiler`）提供每帧 Mesh Render / Backend / 帧总时间与 chunks/tris。

### 插桩成本与正确性
- `XFAWA_PROFILE_EXTRACT` 未设时与基线零差异（`g_activeProfile=nullptr`，计时分支编译为常量条件）。设了只加计数/计时，输出逐位一致（`18 chunks, 5984 tris, meshLit=4308` 与 `optimization_log_2026-08-09.md` 基线相同）。

---

## 2. 调用链（已从源码逐段追踪）

```
帧循环 (WM_TIMER) → renderMultiPrimitiveFrame/renderCanvas3D 入口
 └─ meshPathRenderFrame(canvas, rv, W, H)              xfawa_winrt.cpp:2105
     ├─ version 检查 (canvas.sdfModel.version vs cache->extractedVersion)
     │   ├─ 同步模式 (bench/selftest): meshPathExtractModel() 阻塞
     │   └─ 交互模式: meshPathRequestExtract() 后台线程 (g_meshExtractThread)，帧回退 march
     └─ [cache 就绪后每帧]
         ├─ 视锥剔除 chunk (boxInFrustum vs mesh.bounds) → rasters
         ├─ g_glBackend.RenderMeshes → OpenGLBackend::DrawMeshesInternal   (meshRenderMs)
         │     ├─ MakeCurrentIfNeeded()   （方案5：DC/RC 相同则跳过 wglMakeCurrent）
         │     ├─ BuildMeshCamera + viewport + clear
         │     └─ 每 mesh：cookie 缓存 VBO/IBO（变化才重传）→ bind → glDrawElements
         │        然后 glReadPixels(GL_BGRA_EXT) + 行 memcpy 翻转 → meshPixels_  (方案1)
         └─ [selftest] meshPathSelfTestMarch 比对 (XFAWA_MESH_SELFTEST=1)
 帧尾：
 ├─ 合成到 DIB + meshPathBlitToDIB（整数缩放查表，方案6）  (compositingMs)
 ├─ GDI 2D 元素                                     (gdiPaintMs)
 └─ OpenGLBackend::Present（纹理上传 + 全屏四边形）  (backendMs)

meshPathExtractModel (model, out)                      xfawa_winrt.cpp:1798
 ├─ chunk grid：cell=1.0，CHUNK=16×4×16 cells，+1 cell 边距
 │   (minCx=floor(wb.min)-1 …  range=chunk+1 margin) → jobs
 ├─ nWorkers = min(hardware_concurrency, nJobs)          ← 每调全新 spawn/join 线程
 │   每 worker 每 job:
 │   ├─ meshPathBuildChunkField: QueryCell 邻居+sort/unique+拷贝  [chunkFieldMs]  新增
 │   ├─ field.PrepareCull(): SoA cull 数组
 │   └─ DualContouringExtractor::Extract → extract():
 │        ├─ buildField (角点场采样)        [buildFieldMs]
 │        ├─ 逐 cell 顶点 (12 边 Hermite/edge cache + QEF + 法线梯度) [cellVertexMs]
 │        ├─ 拓扑 (3× 内部边扫描 + quadAroundEdge)  [topologyMs]
 │        ├─ orient                        [orientMs]
 │        └─ dedup (unordered_map)         [dedupMs]
 └─ 按 job 序合并 → out.chunks/out.chunkList；[MeshPath]+[ExtractProfile] 打印
```

---

## 3. 场景 A：首次生成（stress_4096，4096 box 体素压力）

`test_results/stress_4096.xf`：静态 4096 box 填充 33×33×4 实心区域，world `33x5x33`，chunk grid `3x3x3`，27 jobs / 18 非空 chunks / **5984 tris**。4 次运行：

| Run | 提取墙钟(ms) | chunkField | buildField | cellVertex | topology | orient | dedup | Σ阶段 | 并行度 |
|-----|-----|-----|-----|-----|-----|-----|-----|-----|-----|
| 1 | 790.0 | 65.8 | 1483.6 | 1346.0 | 2.1 | 0.1 | 1.5 | 2899.1 | 3.67x |
| 2 | 815.7 | 246.2 | 1433.4 | 1457.9 | 2.2 | 0.1 | 1.7 | 3141.5 | 3.85x |
| 3 | 869.5 | 218.1 | 1696.5 | 1469.4 | 2.4 | 0.1 | 1.5 | 3388.0 | 3.90x |
| 4 | 851.2 | 105.5 | 1841.9 | 1347.6 | 2.2 | 0.1 | 1.8 | 3299.1 | 3.88x |

- **提取墙钟：min 790.0 / avg 831.6 / max 869.5 ms**（帧 1 一次）。
- **Σ阶段占比**（avg Σ=3181.9ms，4 worker 求和口径）：`buildField 50.7%`、`cellVertex 44.2%`、`chunkField 5.0%`、`topology 0.07%`、`orient ~0%`、`dedup 0.05%`。**buildField + cellVertex 占 ~95%**。
- 并行度 3.67–3.90x（4 worker，27 jobs 负载基本均衡；Σ/墙钟≈3.8）。
- 计数器（跨 4 次完全一致，确定性输出）：`cornerEvals=68229`、`evalCalls=112689`、`primIter=105,409,518`（约 935 次 prim 迭代/次 Eval）、`fullEval=12,100,997`（culling 通过 ~11%）、`edgeTests=187758`、`crossingEdges=3952`（2.1% 边穿越）、`cacheLookups=759294`、`cacheHits=571536 (75.3%)`、`crossingCells=3458`、`vertices=3458`、`triangles=5984`。
- 稳态渲染（帧 2–8）：Mesh Render 3.79–7.03ms（avg ~5.8），Backend(GL) 6.6–63ms（波动/首帧噪声），合成 1.2ms。帧总平均 123–175ms 被帧 1 的 ~800ms 提取稀释（(Σ帧)/8）。

---

## 4. 场景 D：正常/大型场景

| 场景 | 内容 | world(cell) | jobs | chunks | tris | 提取墙钟 min/avg/max(ms) |
|------|------|-----------|------|--------|------|--------------------------|
| cube_gallery（普通网格场景） | 平面+box/sphere/圆柱等 ~13 对象 | 24×24×24 | 28 | 8 | 610 | 25.6 / 29.3 / 34.1 |
| minecraft_world_p6（Minecraft 常规） | 824 blocks 16×4×16 | 17×8×17 | 12 | 12 | 3352 | 223.9 / 257.2 / 281.8 |
| stress_4096（体素压力） | 4096 box 33×33×4 | 33×5×33 | 27 | 18 | 5984 | 790.0 / 831.6 / 869.5 |
| stress_128（大型场景，实为 65536 box） | 65536 box 128×128×4 满板 | 129×5×129 | 243 | 162 | 79424 | 12941 / 13075 / 13208 |

- **cube_gallery（正常网格）**：提取仅 ~25–34ms，阶段分布 buildField≈cellVertex（各 ~17–46ms），Mesh Render 3.9–13.7ms。对普通场景提取完全不是问题，**瓶颈在每帧渲染**（Mesh Render + Backend + 合成 ≈ 15–30ms/帧）。
- **minecraft_world_p6**：12 jobs 全部非空（全地形覆盖单 chunk grid 跨 2×3×2），提取 224–282ms，buildField 346–546ms、cellVertex 397–487ms（Σ口径）。
- **stress_128（65536 box）**：提取 12.9–13.2s，并行度 **3.99–4.00x（4 worker 饱和）**；Mesh Render 18.9–56.0ms。此场景 chunk 内几何密度最高，是"大量小网格/高三角面"的代理。

### 规模关系（体素场景）
| 指标 | 4096 box | 65536 box | 比值 |
|------|----------|-----------|------|
| chunks | 18 | 162 | 9.0x |
| jobs | 27 | 243 | 9.0x |
| tris | 5984 | 79424 | 13.3x |
| 提取墙钟 | ~832ms | ~13075ms | **15.7x** |
| 每 chunk 提取 | 46.2ms | 80.7ms | 1.7x |

提取成本超线性于对象数：chunk 数线性 9x，但每 chunk 的 SDF 场采样随局部对象密度上升（满板场景每 chunk 重叠 prim 更多），且 +1 margin 使相邻 chunk 几何重叠。**主导成本是每 chunk 的 `buildField`+`cellVertex` 的 SDF 求值，随"被采样体积×每点 prim 数"增长。**

---

## 5. 场景 B：重复生成（已按结论记录，无法用现有场景触发）

**结论：现有场景中网格路径每进程只提取一次。** 依据（源码+实测）：
- xfw 语言把场景对象声明编译成**编译期常量**参数（`xfawa_llvm_codegen.cpp` `xr_add_scene_object` 发射 `ConstantFP`），每帧重放同一份声明。
- `SDFModel::Put`（`SDFScene.h:321`）只在参数实际变化时 `version++`；相机移动、`autoAnimate`（仅推进 `canvas.time`）都不碰 version。
- 实测：4 个场景 ×3–4 次运行，每次 stdout 均只出现一条 `[MeshPath] extraction #1 (FIRST)`；交互后台路径（`XFAWA_MESH=1` 无 bench，方案D 提取线程）同样只出现一次（849.5ms）。

**重复生成成本特征（跨进程复跑）：**
- 输出完全确定（chunks/tris/计数器逐位一致），墙钟波动 790–870ms（线程调度噪声）。
- **进程内无热缓存收益**：`meshPathExtractModel` 每次调用都会重新 spawn/join 一整套 `std::thread`（`xfawa_winrt.cpp:1895`），且总是写入全新 `MeshPathCache`；若发生重复提取，代价≈首次生成代价（含线程创建/页失效暖机）。

---

## 6. 场景 C：局部修改（已按结论记录，无法用现有场景触发）

**结论：现有场景无法触发局部修改**（对象参数不可动态变化，见 §5 依据）。
代码路径分析（`meshPathRenderFrame:2105` + `meshPathExtractModel`）：
- 任何 `sdfModel.version` 变化（`Put` 变参 / `Resize` / `Clear`）都会在 `meshPathRenderFrame` 中重建**全新** `MeshPathCache` 并全量执行 `meshPathExtractModel`（重算全部 jobs）。
- **不存在按 chunk 失效或增量更新**——局部改一个 box 的提取成本 = 全量首生成成本。这是重复/局部修改场景下的结构性问题，属"待优化"，非本报告实施范围。

---

## 7. TOP 3 瓶颈（网格路径，按贡献排序）

1. **`buildField` 角点场采样（~51% Σ CPU）**：68,229 次角点 Eval，每次平均扫 ~935 个 prim（`primIter=1.05 亿`）。`fullEval=12.1M` 说明 SSE 预筛已挡掉 ~89% prim，但体素满板场景下 chunk 局部对象密度高，单次 Eval 的 prim 扫描仍是绝对大头。
2. **`cellVertex` 逐 cell 顶点（~44% Σ CPU）**：187,758 次边测试（仅 2.1% 穿越），24.7% 未命中 edge cache 的边要算解析 Hermite（场梯度）；再加每顶点 1 次梯度法线（7,410 次 Gradient × 6 Eval）。`edgeCache 命中率 75.3%`，尚有 1/4 的边做重复梯度计算。
3. **`chunkField` chunk 局部场构建（~5% Σ CPU）**：每 job 一个 `std::vector<uint32_t>` 堆分配 + `std::sort/unique` + prim 拷贝 + cull 数组。stress_128 下 Σ 1.6–2.3s。占比小但为纯每-job 分配/排序开销。

`topology`（0.07%）、`orient`（~0%）、`dedup`（0.05%）**几乎为零**——edge cache 使拓扑扫描退化为纯查表，`orient`/`dedup` 遍历量很小。因此任何去重容器/拓扑侧的优化空间都极小。

### 渲染侧
- 稳态 Mesh Render（剔除+GL 光栅+读回）：3.8–56ms，随可见 tris/chunk 数增长；正常场景 ~4–14ms。
- Backend(GL)（Present 纹理上传+blit）6–63ms，波动大（首帧/驱动噪声），正常稳态 ~6–10ms。
- 对普通场景（cube_gallery）帧时间受渲染端主导（~15–30ms/帧），提取仅一次 25–34ms。

---

## 8. 通用 Xraphics 侧 vs 场景特定侧

- **通用侧（与场景无关的引擎结构成本）**：并行度为 3.7–4.0x（4 worker，接近理想）；`topology/orient/dedup` 近零；每帧 Mesh Render + Backend 是体素场景稳态的次要成本、普通场景的主要成本。这些对任何场景都成立。
- **场景特定侧（体素/Minecraft 放大效应）**：`buildField+cellVertex` 的 SDF 求值主导提取，且随体素密度**超线性**增长（4096→65536 box：15.7x 提取 vs 9x chunks）。根因是满板体素的每点 prim 重叠最大化 + chunk margin 几何重叠。同一引擎代码同时处理普通场景与体素场景，瓶颈差异是求值成本的固有属性，不是 Minecraft 特判代码导致。

---

## 9. 下一轮优化建议（仅建议，未实施）

按预估收益排序（每项都需先在本报告框架下再量化确认）：

| 优先级 | 方向 | 依据 | 风险 |
|--------|------|------|------|
| 1 | **SDF 求值开销**（`buildField`+`cellVertex` 的 1.05 亿 prim 迭代）：降低每 Eval 的 prim 扫描，或在 edge cache 未命中时复用角点场的梯度采样 | 占 Σ CPU ~95%；体素场景超线性 | 需保证逐位一致或经 selftest 重新标定；属核心算法域 |
| 2 | **跨阶段采样复用**：`cellVertex` 24.7% 未命中边的解析梯度 与 `buildField` 角点场是否存在重复梯度/距离计算 | 74,430 次未命中边测试 + 7,410 次梯度 | 中 |
| 3 | **重复/增量提取**（现状全量重建，无按 chunk 失效） | §6 结构性结论 | 中-高；且当前语言无法触发 version 变化，需先有动态场景能力 |
| 4 | **提取线程池复用**（现每调用 spawn/join 全量线程） | §5；仅在有重复提取时才有意义 | 低 |
| 5 | 普通场景**渲染端每帧成本**（Mesh Render + Backend + 合成 ≈ 15–30ms/帧） | §7 渲染侧 | 低 |

> 说明：以上均为剖析结论驱动的候选，未在本轮实施（本轮约束为只插桩不优化）。`optimization_log_2026-08-09.md` 记录的方案1/2/3-6 为既有优化，本轮未对其做任何改动。

---

## 10. 原始输出样例（stress_4096，最终格式）

```
[MeshPath] extraction #1 (FIRST): 18 chunks (27 jobs/4 workers, grid 3x3x3 of 16x4x16 cells, world 33x5x33), 5984 tris, 851.2 ms
[ExtractProfile] total=851.2ms chunkField=105.5ms buildField=1841.9ms cellVertex=1347.6ms topology=2.2ms orient=0.1ms dedup=1.8ms (sumStages=3299.1ms, parallelism=3.88x)
[ExtractProfile] evalCalls=112689 (corner=68229 grad=7410*6=44460) primIter=105409518 fullEval=12100997
[ExtractProfile] edgeTests=187758 crossingEdges=3952 cacheLookups=759294 cacheHits=571536 (75.3%) crossingCells=3458 vertices=3458 triangles=5984
```

完整日志：`test_results/scenario_A_run1..4.txt`（A）、`scenario_D_*_run1..3.txt`（D）、`scenario_interactive.txt`（交互后台路径）。
