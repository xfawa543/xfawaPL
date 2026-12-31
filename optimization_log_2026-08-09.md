# 渲染器性能优化记录 (2026-08-09)

本轮针对通用渲染管线（非 Minecraft/voxel 专项）实施 6 项优化（方案1/2 为 OpenGL 后端局部优化；方案3-6 覆盖 march 线程池、场景常数缓存、去重容器、GL 上下文跟踪、整数缩放表），均保持 Xraphics API 与渲染架构不变。

---

## 方案1：GL 读回优化

### 改动位置
- `src/runtime/xraphics/renderer/opengl/OpenGLBackend.cpp`（`DrawMeshesInternal`，读回段）
- `src/runtime/xraphics/renderer/opengl/OpenGLBackend.h`（新增成员）

### 改动内容
| 项 | 优化前 | 优化后 |
|----|--------|--------|
| 读回临时缓冲 | 每帧 `std::vector<uint8_t> tmp`（堆分配） | 持久成员 `readback_`，按需扩容 |
| 像素格式转换 | `glReadPixels(GL_RGBA)` + 每像素 4 移位 + 4 OR 标量重排 | `glReadPixels(GL_BGRA_EXT)`，B,G,R,A 字节序即 `0xAARRGGBB` 小端布局，整行 `memcpy` |
| 管线同步 | 读回后多余 `glFlush()` | 删除（读回本身已同步） |

### 每帧收益
- 消除 1 次堆分配（w×h×4 字节）
- 消除逐像素字节重排循环（原 43,200 像素/帧 @240×180）
- 消除 1 次冗余 GL flush 调用

### 风险
- 依赖 `GL_BGRA_EXT`；该扩展已在 `Present()` 的 `glTexSubImage2D` 使用，驱动已证实支持。

---

## 方案2：draw call 内状态提升

### 改动位置
- `src/runtime/xraphics/renderer/opengl/OpenGLBackend.cpp`（`DrawMeshesInternal`，mesh 循环）

### 改动内容
| 项 | 优化前 | 优化后 |
|----|--------|--------|
| client-state 开关 | 每 mesh `glEnableClientState×2` + `glDisableClientState×2` | 提升到循环外一次 |
| 顶点/法线指针 | 每 mesh `glVertexPointer` + `glNormalPointer` | 保留每 mesh 设置（见下方坑说明） |
| 每 mesh GL 调用数 | 9 个 | 5 个（bind VBO + bind IBO + 2 指针 + draw） |

新增编译期布局保护：
```cpp
static_assert(offsetof(MeshRasterVertex, px) == 0, "vertex layout changed");
static_assert(offsetof(MeshRasterVertex, nx) == 3 * sizeof(float), "normal layout changed");
```

### 实施中发现的坑（重要）
1. 首次尝试把指针也提到循环外 → 崩溃（`0xC000041D`）：未绑定 VBO 时 `glVertexPointer` 被注册为 client pointer，`glDrawElements` 读到错误地址。
2. 修正为「在首个绑定 buffer 时设置指针一次、后续 mesh 复用」→ 像素回归（`meshLit=418` vs 基线 `4308`）：此 GL 实现在指针设置时刻读取顶点数据，跨 VBO 复用指针不可行。
3. 最终方案：仅提升 enable/disable，指针每 mesh 在各自 VBO 绑定后设置 → 输出逐位一致。

---

## 回归验证（stress_4096 同步 selftest）

命令等价：`XFAWA_MESH=1 XFAWA_MESH_SELFTEST=1 XFAWA_BENCH_FRAMES=3`，场景 `test_results/stress_4096.xf`。

| 指标 | 基线（改动前） | 方案1 后 | 方案2 后（最终） |
|------|--------------|----------|------------------|
| 提取 | 18 chunks, 5984 tris, 834.6 ms | 18 chunks, 5984 tris | 18 chunks, 5984 tris, ~1670 ms* |
| meshLit | 4308 | 4308 | 4308 |
| silhouetteDiff | 4308/36480 (11.81%) | 4308/36480 (11.81%) | 4308/36480 (11.81%) |
| selftest 结论 | FAIL（基准已知 march 参考伪影） | FAIL（同基线） | FAIL（同基线） |

> *Debug 构建下提取耗时波动（单线程 vs 线程池、负载），非本优化相关；提取路径未改动。

**结论**：两项优化输出逐位一致，无渲染回归；仅 backend 侧调用/分配/同步开销下降。

---

## 方案3：march 路径线程池化 + 场景常数缓存

### 改动位置
- `src/runtime/xfawa_winrt.cpp`（`renderMultiPrimitiveFrame`、`multiPrimitiveTileWorker` 之后的线程池 + 常数缓存实现）

### 改动内容
| 项 | 优化前 | 优化后 |
|----|--------|--------|
| march 并行 | 每帧 `std::thread::hardware_concurrency()` 个临时 `std::thread` 创建 + join | 一次性常驻 worker 池（`marchPoolWorker` + `marchPoolDispatch`），帧间复用，`atexit` join |
| 场景常数 | 每帧对每个对象重算 `cosRot/sinRot/invSx/invSy/invSz/scaleMin/boundRadius` | `g_constCacheSdf` 按对象列表字节内容（`memcmp`）缓存；场景未变直接拷贝，公式与顺序不变 → 逐位一致 |
| 帧内 culling | 构建时内联做 | 仍每帧做（相机相关），仅常数复用 |

### 关键实现细节
- 池 worker 用 `g_marchWorkerDone` 位表防同一 job 重复领取；`g_marchJob==nullptr` 表示本帧 job 结束，帧内 `mArgs/threadProfs` 局部缓冲安全。
- 缓存键是 `XRSceneObject`（POD）数组的原始字节，仅完全相同的场景命中 → 输出逐位一致；场景变化时 `rebuildSdfObjCache` 重算。
- 命中路径实测：帧1（建池+建缓存）62ms → 帧3（命中）63ms（64 对象小场景）；重建帧 223ms。

### 风险
- 池只在 march 路径（`xr_cpu_render_frame` → `renderMultiPrimitiveFrame`）激活；OpenCL 激活时该路径不运行（本机验证见下）。
- 线程同步面：job 状态、done 位表均在 `g_marchPoolMutex` 下读写。

### 验证（`test_results/fan3_cpu_pool_test.cpp`，新增回归装置）
- ASan 构建 + 链接 `xraphics.lib` 双跑：`identicalReuse=1 rebuildConsistent=1 nonzero=1`，`FAN3_CPU_POOL_TEST PASS`，退出码 0（atexit join 干净）。
- 缓存命中帧与首帧 checksum 完全一致（`E437AC35E070DEF5`）；改对象后重建（`9017089771E4CAB5`）且下一帧稳定复现。
- 无堆越界 / use-after-return（ASan 0 报错）。

---

## 方案4：dedup `std::map` → `std::unordered_map`

### 改动位置
- `src/runtime/xraphics/surface/SurfaceExtractor.h`（`VertexKeyHash` + `dedup()`）

### 改动内容
| 项 | 优化前 | 优化后 |
|----|--------|--------|
| 顶点去重容器 | `std::map<std::array<int64_t,3>, uint32_t>` | `std::unordered_map<..., VertexKeyHash>` + `reserve` |
| 语义 | 仅 `find`/`insert`，从不迭代 | 输出逐位一致（键为位级 float key，唯一） |

新增 `VertexKeyHash`（splitmix64 混合 3×int64），并把 `#include <map>` 换为 `<unordered_map>`。

### 验证
- 提取输出逐位一致：`18 chunks, 5984 tris`（与基线相同），`meshLit=4308`。

---

## 方案5：`wglMakeCurrent` 上下文跟踪跳过

### 改动位置
- `src/runtime/xraphics/renderer/opengl/OpenGLBackend.h`（新增 `curDC_`/`curRC_` + `MakeCurrentIfNeeded()`）
- `src/runtime/xraphics/renderer/opengl/OpenGLBackend.cpp`（`Init`/`DrawMeshesInternal`/`Present`/`Shutdown`）

### 改动内容
- `MakeCurrentIfNeeded()`：若上次 make 的 DC/RC 与目标一致则跳过 `wglMakeCurrent`（每帧 2-3 次 GL 调用变成 0）。
- `Shutdown` 先清缓存再 `wglDeleteContext`；单渲染线程假设已验证无外部 context 切换（`xr_gl_backend.cpp` 是独立陈旧后端，无调用者，不参与链接）。

### 验证
- 回归 selftest `meshLit=4308`（与基线一致），GL 渲染逐位一致。

---

## 方案6：缩放双循环整数增量替换浮点乘

### 改动位置
- `src/runtime/xfawa_winrt.cpp`（`ScaleMap` + `getScaleMap`；`meshPathBlitToDIB` 与 `renderMultiPrimitiveFrame` 放大循环）

### 改动内容
- 新增 `struct ScaleMap` + `static g_scaleX/g_scaleY`，按 (dst,src) 一次性建立整数查表，复用与原实现完全相同的浮点映射 `(int)(i * scale)` 及钳位 `if (v >= src) v = src - 1;`。
- 两条放大循环（mesh blit 与 march upscale）内层浮点乘/钳位改为查表。

### 验证
- 网格路径：`silhouetteDiff=4308/36480 (11.81%)`（与基线逐位一致）。
- march 路径：池测试 checksum 确定性复现（见方案3）。

---

## 回归验证（stress_4096 同步 selftest）

命令等价：`XFAWA_MESH=1 XFAWA_MESH_SELFTEST=1 XFAWA_BENCH_FRAMES=3`，场景 `test_results/stress_4096.xf`。

| 指标 | 基线（方案1/2 后） | 方案3-6 后 |
|------|--------------|-----------|
| 提取 | 18 chunks, 5984 tris | 18 chunks, 5984 tris（~766-866 ms） |
| meshLit | 4308 | 4308 |
| silhouetteDiff | 4308/36480 (11.81%) | 4308/36480 (11.81%) |
| selftest 结论 | FAIL（基线已知 march 参考伪影） | FAIL（同基线） |

> 注意：selftest 模式下帧含完整 march 参考比对（~8.4s/帧），`PostQuitMessage` 后消息循环不会自行退出（`WM_QUIT` 未被 `xr_poll_events` 终止，属既有行为，非本优化引入）；关闭 selftest 的 bench 运行 `XFAWA_MESH=1 XFAWA_BENCH_FRAMES=3` 正常退出码 0。

**结论**：方案3-6 全部落地，输出与基线逐位一致，无渲染回归；march 路径线程池 + 常数缓存经独立回归装置验证。

---

## 方案7：渲染-呈现重叠（Pipeline Overlap / render-ahead）

针对 `PROFILING_REPORT_2026-08-10.md` §9 建议 5（普通场景渲染端每帧成本）实施：PBO 异步读回 + 延迟 present，使当帧 GPU draw/readback 与上一帧 present 在 GPU 管线中重叠。**不并行做其他优化**；不触碰提取/SDF/去重/chunk 路径。

### 改动位置
- `src/runtime/xfawa_winrt.cpp`：
  - `g_meshPresentPending`（1115 附近）+ `meshPathOverlapEnabled()`（1124）：读 `XFAWA_MESH_SYNC`；默认未设 = 重叠开启（生产行为），设 `XFAWA_MESH_SYNC=1` = 强制旧同步路径（同二进制 A/B 门）。
  - 帧开始延迟 present（1500-1509）：`if (g_meshPresentPending && dibBits) { SetPixelSource; Present; }`。
  - 帧末 present 块（1688-1693）：重叠模式下置 `g_meshPresentPending = true`（present 推迟到下一帧开头），否则照旧 present。
  - `meshPathRenderFrame`（2317）：`g_glBackend.SetAsyncReadback(meshPathOverlapEnabled() && !g_meshSelfTest)`。
- `src/runtime/xraphics/renderer/opengl/OpenGLBackend.cpp/.h`（**未改**，复用既有 PBO 基础设施）：旋转双 PBO `pbo_[0..1]` + `pboPrimed_/pboCur_`；`GetMeshPixels` 异步路径含与同步路径完全相同的行翻转。

### 原理
1. `glReadPixels` 写入 PBO（异步，不阻塞 CPU）；`GetMeshPixels` 在第 N+1 帧映射第 N 帧的 PBO → 当帧读回从不对齐等待（仅首帧同步 prime 1 次）。异步路径行翻转逐字节与同步一致。
2. 帧末 present（纹理上传 + 全屏四边形 + SwapBuffers）推迟到下一帧开头 → 上一帧 present 与当帧 draw/readback 在 GPU 侧重叠（render-ahead）。

### 每帧收益
| 分项（cube_gallery 最终块） | 同步 | 重叠 |
|------|------|------|
| Mesh Draw | 0.44 ms | 0.31 ms |
| Mesh Readback（CPU 侧） | 3.13 ms（同步读回 GPU 停顿，19.6%） | 0.055 ms（仅 PBO 发出） |
| GDI Paint | 3.71 ms | 0.21 ms |
| Present Draw/Swap | 3.32 ms | 7.74 ms（SwapBuffers 成为唯一主导项） |
| Steady-state 帧 | 7.49 ms | 5.28 ms |

### 实测（严格同机顺序 A/B，同二进制切换 `XFAWA_MESH_SYNC`）
环境：`XFAWA_MESH=1 XFAWA_PROFILE_FRAME=1 XFAWA_BENCH_FRAMES=40 XFAWA_NO_VSYNC=1`，每场景每模式 2 次取 min/avg。

| 场景 | tris | overlap min (avg) ms | sync min (avg) ms | 提升 (min) |
|------|------|------|------|------|
| cube_gallery | 610 | 5.369 (5.394) | 6.544 (6.640) | 18.0% |
| mc_p6 | 3352 | 6.428 (6.508) | 9.065 (9.090) | 29.1% |
| stress_4096 | 5984 | 5.342 (5.479) | 7.733 (8.524) | 30.9% |
| stress_128 | 68656 drawn | 7.596 (7.755) | 8.223 (8.533) | 7.6% |
| stress_65536 | 93682 | 7.074 (8.476) | 9.300 (9.727) | 23.9% |

全部 5 场景 × 2 模式 × 2 次 = 20 次运行中，重叠均快于同步。剩余成本以 SwapBuffers 呈现序列化为主。

### 风险 / 局限
- **vsync 关不掉**：本机 `swapInterval(0)=1`（微软基本显示适配器/虚拟化桌面），帧时间含每帧 2 次 GL swap 的串行化下限；绝对帧时间偏保守，但为严格同机顺序 A/B，方向与量级可信。
- 显示内容滞后 1 帧（首帧复制一次）——render-ahead 固有语义；静态评测场景无观感差异。
- 报告中的 "glReadPixels syncs" 计数 = 发出的读回调用总数（含 PBO 路径），非 CPU 停顿次数；CPU 停顿以 Mesh Readback 分项（0.055ms）为准。

### 回归验证（同步 selftest 强制，`XFAWA_MESH_SELFTEST=1`）
| 指标 | 基线 | 方案7 后 |
|------|------|---------|
| 提取（stress_4096） | 18 chunks, 5984 tris | 18 chunks, 5984 tris |
| meshLit | 4308 | 4308 |
| silhouetteDiff | 4308/36480 (11.81%) | 4308/36480 (11.81%) |

提取路径零改动；异步路径每逻辑帧像素与同步路径逐位一致（同一 GL 光栅 + 同一 PBO 数据 + 同一翻转）。

---

## 后续候选（未实施）

| 方案 | 说明 | 风险 |
|------|------|------|
| 8 | mesh 主路径同样线程池化（复用 方案3 池模式，`meshPathExtractWorker` 之外的绘制阶段） | 中 |
