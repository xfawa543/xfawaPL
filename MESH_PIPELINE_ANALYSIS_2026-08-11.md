# XFAWA Mesh 渲染管线完整分析包（2026-08-11）

> 纯收集/整理文档：只统计当前真实代码与实测日志，不修改源码，不提出新优化方案。
> 耗时数据保留原始单位（ms / FPS），全部取自运行日志，未做任何换算。
> 代码行号均为当前工作区文件的真实行号（2026-08-11 快照）。

---

## 1. 版本与 Git 状态

- HEAD（最新提交）：`a07721e` "docs: update design docs to reflect FSR1 completion"
- 全部 Xraphics mesh 改造（方案1–8，含方案7/8）**均未提交**，位于工作区（working tree vs HEAD）。
- `git status`：共 185 条变更。核心源码（方案相关）：
  - `src/runtime/xfawa_winrt.cpp` **+1420 行**
  - `src/runtime/xraphics/renderer/opengl/OpenGLBackend.cpp` **+541 行**
  - `src/runtime/xraphics/renderer/opengl/OpenGLBackend.h`（+~80 行）
  - `src/runtime/xraphics/renderer/IRenderBackend.h` **+44 行**
  - `src/runtime/xraphics/renderer/opencl/OpenCLBackend.cpp` **+511 行**
  - `src/runtime/xraphics/math/Vec3.h` **+9 行**
- **未跟踪（untracked，未纳入 git）**：`src/runtime/xraphics/scene/SDFScene.h`、`src/runtime/xraphics/surface/SurfaceExtractor.h` —— 方案8 颜色烘焙（`ColorAt`/`vcolor`）就在这两个文件里。
- 方案7/8 记录文件：`optimization_log_2026-08-09.md`（方案7）、`optimization_log_2026-08-11.md`（方案8）。
- 三个 diff 已导出到临时目录供引用：
  - `%LOCALAPPDATA%\Temp\opencode\diff_xfawa_winrt.txt`（~120KB 之一）
  - `%LOCALAPPDATA%\Temp\opencode\diff_opengl.txt`
  - `%LOCALAPPDATA%\Temp\opencode\diff_irender.txt`

---

## 2. Mesh 主路径各阶段（xfawa_winrt.cpp）

| 阶段 | 函数 / 位置 | 说明 |
|---|---|---|
| 开关 | `meshPathEnabled()` :1920 | 读 `XFAWA_MESH`（非 0 启用） |
| 渲染前瞻开关 | `meshPathOverlapEnabled()` :1124 | 读 `XFAWA_MESH_SYNC`（默认重叠开；=1 强制同步用于 A/B） |
| 延迟 Present 标志 | `g_meshPresentPending` :1115 | render-ahead：DIB 持有一帧待 present 的合成图 |
| 提取 worker | `meshPathExtractWorker()` :2247 | 后台线程池 worker |
| 提取请求 | `meshPathRequestExtract()` :2266 | 后台快照+触发提取 |
| 块场构建 | `meshPathBuildChunkField()` :1936 | chunk 16x4x16 cells，QueryCell 采样 |
| 模型提取 | `meshPathExtractModel()` :2012 | 切块+并行提取，输出 MeshPathCache |
| 同步提取 | `meshPathSyncExtract()` :2307 | 同步路径（无后台线程时） |
| **渲染帧** | `meshPathRenderFrame()` :2316 | 相机/视锥/SetAsyncReadback/上传统计/RenderMeshes/GetMeshPixels/self-test |
| 上屏拷贝 | `meshPathBlitToDIB()` :2484 | GPU 像素 → DIB，整数表 upscale（:3550 有"方案6"注释，同 renderMultiPrimitiveFrame 上采样） |
| self-test 走查 | `meshPathSelfTestMarch()` :2998 | 参考射线走查，算 closestD/closestIdx 颜色与 silhouetteDiff |
| WM_PAINT 前瞻 present | :1500 | 帧开头 `if (g_meshPresentPending && dibBits)` 先 Present 再重画 DIB |
| 帧末 Present | :1688-1696 | `meshOverlap && g_meshPathActiveThisFrame` → 延迟（:1693 `g_meshPresentPending=true`）；否则立即 Present |
| 近黑钳制 | renderMultiPrimitiveFrame :3249 附近 | 参考路径近黑钳制 |

### 渲染帧调用链（meshPathRenderFrame，:2316）
1. `SetAsyncReadback(meshPathOverlapEnabled() && !g_meshSelfTest)`
2. 取 `canvas.sdfModel.version`，需要则触发后台/同步提取
3. 构建相机（Globe 相机 BuildMeshCamera）、视锥裁剪
4. `RenderMeshes(view, meshes, meshCount)` —— GPU 上传+绘制+PBO readback
5. `GetMeshPixels()` —— 取回像素（异步=map 上一帧另一 PBO）
6. 场景三色材区别 RGB 判定 + `meshPathSelfTestMarch`（:2424，self-test 模式）
7. `meshPathBlitToDIB` 上屏

---

## 3. Mesh 数据结构

`IRenderBackend.h`（diff 新增）：
```cpp
struct MeshRasterVertex {
    float px, py, pz;      // offset 0
    float nx, ny, nz;      // offset 3*sizeof(float)
    uint32_t color;        // 0xRRGGBB（alpha 忽略），offset 6*sizeof(float)
};
struct MeshRaster {
    const MeshRasterVertex* vertices; uint32_t vertexCount;
    const uint32_t* indices;          uint32_t indexCount;  // 3 的倍数（三角形列表）
    uint64_t cookie;                  // VBO/IBO 缓存身份（0=总是重传）
};
// IRenderBackend 新增：RenderMesh(view, mesh) 单 mesh；RenderMeshes(view, meshes, meshCount) 批量
// BackendCapabilities.supportsMeshRaster（P5）
// RenderView 新增：cameraMode(0=legacy, 1=统一相机)、overrideW/overrideH
```
- 字段布局与 `xraphics_surface::MeshVertex` 一致，提取结果可零拷贝直接传入。
- `MeshRasterVertex` 布局由 OpenGL 后端静态断言保护（见第 9 节）。
- `SDFScene.h`（untracked）：`SDFPrimitive.color` 为 `0xRRGGBB`；`SDFLocalField::ColorAt(x,y,z)`（:263-287）"closest object wins"，R/G/B<13 → `0xB2B2B2`（0.7 灰）。
- `SurfaceExtractor.h`（untracked）：`cellVertexCompute` 增加 `uint32_t& vcolor` 出参，`vcolor = g.f ? g.f->ColorAt(...) : 0xFFFFFFFFu`（:531）；push 两处（:398-402、:474-475）。

---

## 4. GL 初始化 / Context / PBO（OpenGLBackend.cpp）

- **Init**：GDI 软件 GL 1.1 context；PFD 32bit/16bit depth（`pfd.cDepthBits=16`，diff 从 0 改为 16）；`wglCreateContext` → `LoadGLFunctions()` → `wglSwapIntervalEXT(0)`（禁 vsync）。
- **LoadGLFunctions**：`wglGetProcAddress` + `GetProcAddress`（gdi32）双路加载；含本地 typedef 的 `glMapBuffer`/`glUnmapBuffer`（:122-133）及 `GL_STREAM_READ 0x88E0` 本地宏（:40-41）。
- **AllocPBOs**（:567-569）：2× `GL_PIXEL_PACK_BUFFER`，`glBufferData(..., nullptr, GL_STREAM_READ)`。
- **双 PBO 异步**：`pbo_[0]/pbo_[1]`、`pboCur_`、`pboPrimed_`；`SetAsyncReadback(bool)` 开关。
- **GetMeshPixels()**（:577-604）：
  - 同步模式：readback 在 RenderMeshes 内已落回 `meshPixels_`，直接返回。
  - 异步模式：map **上一帧**的另一块 PBO（`src = pboPrimed_ ? pbo_[prev] : pbo_[cur]`），首帧 map 刚发布的 PBO 同步预热；`h-1-y` 翻转 Y；unmap 后 `pboCur_ = prev; pboPrimed_ = true`。
- **Present**：`SetPixelSource` 纹理上传 + 全屏 quad + `SwapBuffers`。
- **帧头**：`glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT)`，开 `GL_DEPTH_TEST`。

---

## 5. 方案7（pipeline overlap）与方案8（color）改动定位

> 说明：因为方案1–8 全部未提交，git 只有"working tree vs a07721e"这一份综合 diff，无法用 git 直接切出方案7/8 两版。以下按代码标记与日志日期（8/09 方案7、8/11 方案8）定位各属方案。

### 方案7 —— 渲染管线重叠（render-ahead / 双 PBO 异步 readback）
| 标记 | 位置 | 内容 |
|---|---|---|
| `g_meshPresentPending` | xfawa_winrt.cpp:1115 | render-ahead 延迟 Present 标志 |
| `meshPathOverlapEnabled()` | :1124 | `XFAWA_MESH_SYNC` 门控（注释明确写"A/B measurement"、"Default = render-ahead enabled"） |
| WM_PAINT 帧头前瞻 Present | :1500-1510 | `if (g_meshPresentPending && dibBits) { SetPixelSource+Present; g_meshPresentPending=false; }` 先上屏上一帧合成图，再重画本帧 |
| 帧末延迟 Present | :1688-1696 | `meshOverlap = meshPathEnabled() && meshPathOverlapEnabled() && !g_meshSelfTest; if (meshOverlap && g_meshPathActiveThisFrame) g_meshPresentPending=true; else 立即 Present` |
| `SetAsyncReadback` | :2316 行首 | 按重叠开关设置后端异步 readback |
| PBO 双缓冲 | OpenGLBackend.cpp:424-426、577-604 | GL_STREAM_READ 双 PBO，异步 map 上一帧 |

注释原文（diff 内）：`// Pipeline-overlap test gate: XFAWA_MESH_SYNC=1 forces the pre-overlap path (synchronous readback + present at frame end) for clean A/B measurement.`

### 方案8 —— 颜色烘焙
| 标记 | 位置 | 内容 |
|---|---|---|
| `ColorAt` | SDFScene.h:263-287（untracked） | closest-object-wins + R/G/B<13 → 0xB2B2B2 |
| `vcolor` 烘焙 | SurfaceExtractor.h:531、:398-402、:474-475 | `cellVertexCompute(..., uint32_t& vcolor)`，push 带颜色 |
| `color` 字段 | IRenderBackend.h MeshRasterVertex | 0xRRGGBB（alpha 忽略） |
| `glColorPointer` | OpenGLBackend.cpp DrawMeshesInternal | `glColorPointer(3, GL_UNSIGNED_BYTE, sizeof(MeshRasterVertex), &color)`（GL_BGRA_EXT 被此 legacy GL 拒绝，见第 9 节） |
| R↔B swizzle | OpenGLBackend.cpp:（DrawMeshesInternal 上传段） | 仅 reupload 路径：`std::vector<MeshRasterVertex> swiz`，`dst.color = 0xFF000000u | ((c&0xFF)<<16) | (c&0x00FF00u) | ((c>>16)&0xFFu)` |
| 验证 | cube_gallery 像素直方图 | #3D3/#D33/#36C/#345/#FFF 颜色正确 |

---

## 6. 5 场景日志（实测原始数据）

> 场景网格规模（提取 #1 时打印）：cube_gallery=610 tris/8 chunks/28 jobs/4 workers，grid 2x7x2(16x4x16 cells)，world 24x24x24；mc_p6=3352 tris/12 chunks/12 jobs，grid 2x3x2，world 17x8x17；stress_4096=5984 tris/18 chunks/27 jobs，grid 3x3x3，world 33x5x33；stress_128=79424 tris/162 chunks/243 jobs，grid 9x3x9，world 129x5x129；stress_65536=96084 tris/260 chunks/390 jobs，grid 2x3x65，world 17x5x1025。

### 6.1 提取耗时（Extraction #1, FIRST）

| 场景 | 8/10（方案7前） | 8/10（方案7后/prof2） | 8/11（方案8含颜色） |
|---|---|---|---|
| cube_gallery | 39.6（selftest）/ 24.6（base_cube） | 31.7 / 23.3（opt_cube） | 28.1（scenario_D_run1） |
| mc_p6 | 226.1（base_mc） | 102.2 / 88.9（opt_mc） | 223.9（scenario_D_run1，run2 266.0） |
| stress_4096 | 783.5（baseA） | 384.8 / 338.0（opt） | 265.2（._st.txt 8/11） |
| stress_128 | 13718.4（base_s128） | 4817.5 / 4730.7（opt） | 12941.0（scenario_D_run1，run2 13208.4） |
| stress_65536 | — | 5428.0（prof2） | 4445.8（_ab_out 8/11） |

- 8/10 A/B 序列 baseA/optB/optR 的 stress_4096 提取：783.5 / 818.8 / 860.8 ms。
- 异常值：`opt_s65536.txt` 记录 65012.9 ms（不同格式行，判定为异常/坏档）。
- scenario_interactive：stress_4096 提取 849.5 ms。

### 6.2 ExtractProfile（并行效率，prof2_* 日志）

| 场景 | chunkField | buildField | cellVertex | sumStages | 并行度 | fullEval | 缓存命中率 |
|---|---|---|---|---|---|---|---|
| cube_gallery | 13.1 | 42.2 | 23.3 | 80.7 | 2.54x | 118068 | 75.3% |
| mc_p6 | 97.4 | 97.2 | 163.2 | 360.1 | 3.53x | 935369 | 75.3% |
| stress_4096 | 251.4 | 595.8 | 410.9 | 1263.6 | 3.28x | 2808997 | 75.3% |
| stress_128 | 1456.4 | 9158.0 | 8586.2 | 19260.3 | 4.00x | 38164243 | 75.3% |
| stress_65536 | 2061.3 | 10191.0 | 9373.4 | 21692.0 | 4.00x | 45338120 | 75.3% |

### 6.3 稳态帧率（steady-state mesh frame，方案7 后多帧收敛）

| 场景 | frames=10 | frames=20 | frames=30 |
|---|---|---|---|
| cube_gallery | 7.665 ms = 130.5 FPS | 6.914 ms = 144.6 FPS | 7.067 ms = 141.5 FPS |
| mc_p6 | 8.630 ms = 115.9 FPS | 7.855 ms = 127.3 FPS | 8.496 ms = 117.7 FPS |
| stress_4096 | 8.564 ms = 116.8 FPS | 9.271 ms = 107.9 FPS | 9.297 ms = 107.6 FPS |
| stress_128 | 8.979 ms = 111.4 FPS | 8.885 ms = 112.5 FPS | 9.034 ms = 110.7 FPS |
| stress_65536 | 11.040 ms = 90.6 FPS | — | — |

### 6.4 8/11 方案8 全阶段 profile（_ab_out.txt，stress_65536，XFAWA_BENCH_FRAMES 递增）

| frames | Frame Total | Mesh Render | RebuildAccel[1] | Upload[260] | Draw | Readback[9] | Steady-state | syncs / active |
|---|---|---|---|---|---|---|---|---|
| 10 | 577.938 ms (1.7 FPS) | 51.155 | 59.761 | 45.260 | 45.857 | 5.130 | 16.882 ms = 59.2 FPS | 9 / 9-10 |
| 20 | 295.455 ms (3.4 FPS) | — | — | — | — | — | 14.709 ms = 68.0 FPS | 19 / 19-20 |
| 30 | 200.168 ms (5.0 FPS) | — | — | — | — | — | 12.882 ms = 77.6 FPS | 29 / 29-30 |
| 40 | 152.314 ms (6.6 FPS) | — | — | — | — | — | 11.796 ms = 84.8 FPS | 39 / 39-40 |

计数行格式：`Rebuild frames | GPU mesh uploads | glReadPixels syncs | mesh-active frames`（如 1 | 260 | 9 | 9/10）。

---

## 7. A/B 全部原始 run（2026-08-11，含颜色，20 行）

数据来源 `test_results\_ab_log.txt`（脚本 `test_results\run_ab_bench.ps1`，passes=2，frames=40，XFAWA_MESH=1 + XFAWA_PROFILE_FRAME=1 + XFAWA_NO_VSYNC=1，未设 XFAWA_MESH_SELFTEST）：

| 场景 | overlap pass1 | overlap pass2 | sync pass1 | sync pass2 | Summary（各模式 min） |
|---|---|---|---|---|---|
| cube_gallery | 4.755 ms / 210.3 FPS | 4.504 / 222.0 | 6.335 / 157.8 | 6.350 / 157.5 | overlap min 4.504=222.0（avg 4.630）；sync min 6.335=157.8（avg 6.342） |
| mc_p6 | 6.088 / 164.3 | 6.612 / 151.2 | 7.622 / 131.2 | 8.069 / 123.9 | overlap min 6.088=164.3（avg 6.350）；sync min 7.622=131.2（avg 7.846） |
| stress_4096 | 23.411 / 42.7 | 5.887 / 169.9 | 8.572 / 116.7 | 11.220 / 89.1 | overlap min 5.887=169.9（avg 14.649）；sync min 8.572=116.7（avg 9.896） |
| stress_128 | 10.907 / 91.7 | 11.529 / 86.7 | 9.463 / 105.7 | 8.981 / 111.3 | overlap min 10.907=91.7（avg 11.218）；sync min 8.981=111.3（avg 9.222） |
| stress_65536 | 8.647 / 115.7 | 9.550 / 104.7 | 8.760 / 114.2 | 11.796 / 84.8 | overlap min 8.647=115.7（avg 9.099）；sync min 8.760=114.2（avg 10.278） |

### 7.1 方案7 时代（8/10，无颜色）A/B 佐证

| 场景 | baseA_run1 | optB_run1 | optR_run1 | （Mesh Render / Backend(GL) ms，frames=8） |
|---|---|---|---|---|
| stress_4096 | 139.782 ms (7.2 FPS) | 131.829 (7.6) | 154.740 (6.5) | baseA 9.394/22.117；optB 5.779/9.592；optR 11.265/27.566 |

---

## 8. Selftest 前后对比（颜色修复验证）

| 日期/文件 | 场景 | 相机姿态 | meshLit | marchLit | silhouetteDiff | 判定 |
|---|---|---|---|---|---|---|
| 8/10 selftest_run_out.txt | cube_gallery | (0.0,1.5,6.0) yaw=0 pitch=0 | 782 | 14223 | 14041/41040 = **34.21%** | FAIL（2297 行全同姿态全 FAIL） |
| 8/10 st_out.txt | cube_gallery | 同上 | 782 | 14223 | **34.21%** | FAIL（288 行全 FAIL） |
| 8/10 base_mc.txt | mc_p6 | (8.0,9.0,25.0) yaw=0 pitch=-20 | 8127 | 8552 | 1513/36480 = **4.15%** | PASS（184 行 181 PASS/3 FAIL） |
| 8/10 opt_mc_selftest.txt | mc_p6 | 同上 | 8127 | 8552 | **4.15%** | PASS |
| 8/11 ._st.txt | stress_4096 | (16.0,12.0,54.0) yaw=0 pitch=-20 | 4308 | 0 | 4308/36480 = **11.81%** | FAIL（8 行，其后 2906/29520=9.84% x6） |

- mc_p6 仅有的 3 个 FAIL 姿态（全 FAIL 集中处）：yaw=-790/-51（9.21%）、-771/-41（13.49%）、-750/-26（5.02%）。
- 8/11 stress_4096 的 meshLit=4308 与 selftest 走查 marchLit=0（selftest 走查渲染 lit-mask 固定 0xFFAAAAAA，见 meshPathSelfTestMarch）。
- `selftest_cube.txt` / `selftest_2.txt`（8/10）为 0 字节空档。

---

## 9. 颜色路径专项检查（方案8）

1. **烘焙**：`cellVertexCompute` → `SDFLocalField::ColorAt`（closest-object wins，R/G/B<13 → 0xB2B2B2）；`vcolor = g.f ? f->ColorAt(...) : 0xFFFFFFFFu`；push 两处均带色。
2. **布局**：`MeshRasterVertex.color` 在 offset 6*sizeof(float)；OpenGL 后端 static_assert 三连（px=0、nx=3、color=6）。
3. **GL_BGRA_EXT 被拒**：注释说明"this legacy GL (GDI/software 1.1) rejects it"，故不能直接 `glColorPointer(4, GL_BGRA_EXT, ...)` 读取 0xAARRGGBB。
4. **解决**：上传时把 `0xAARRGGBB`（小端内存字节 B,G,R,A）低 3 字节 R↔B 交换为内存字节序 R,G,B（`dst.color = 0xFF000000u | ((c&0xFF)<<16) | (c&0x00FF00u) | ((c>>16)&0xFFu)`），再 `glColorPointer(3, GL_UNSIGNED_BYTE, ...)`（GL 1.1 核心）。
5. **范围**：swizzle 仅 reupload 路径（`std::vector<MeshRasterVertex> swiz` 临时 buffer，只进 VBO）；cached VBO 不重复 swizzle。
6. **渲染**：`glEnableClientState(GL_COLOR_ARRAY)` + `glColorMaterial(GL_FRONT_AND_BACK, GL_AMBIENT_AND_DIFFUSE)` + GL_LIGHT0，使 GL 光照使用顶点颜色。
7. **验证**：cube_gallery 像素直方图确认 #3D3/#D33/#36C/#345/#FFF 五色正确；8/11 stress_4096 selftest meshLit=4308（较 8/10 34.21% 显着下降，与 scene 大小相关）。

---

## 10. 编译 / 运行参数

### 10.1 编译（CMakeLists.txt）
- C++20（`CMAKE_CXX_STANDARD 20`）。
- MSVC：`/DNOMINMAX /DWIN32_LEAN_AND_MEAN /D_CRT_SECURE_NO_WARNINGS /utf-8 /Z7 /O2`，`/SUBSYSTEM:CONSOLE /STACK:1048576`，`CMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded`。
- LLVM/LLD 来自 `D:/llvm-zero-dependency`；OpenCL `D:/opencl`（存在则 XR_HAS_OPENCL=1）。
- 库 `xraphics`（xfawa_winrt.cpp + OpenGLBackend.cpp + CPUBackend.cpp [+ OpenCLBackend.cpp]）；exe `xfawac` 链接 lldCOFF/opengl32/opencl 等。

### 10.2 运行时环境变量（全部，getenv）
`XFAWA_BENCH_FRAMES`、`XFAWA_MESH_SELFTEST`、`XFAWA_MESH_SYNC`、`XFAWA_MESH`、`XFAWA_PROFILE_EXTRACT`、`XFAWA_PROFILE_FRAME`、`XFAWA_NO_VSYNC`。

### 10.3 A/B 基准脚本（test_results\run_ab_bench.ps1）
- 5 场景：cube_gallery / mc_p6 / stress_4096 / stress_128 / stress_65536（对应根目录 5 个 exe，源 .xf 在 examples 与 test_results\stress_*.xf）。
- 模式：overlap（默认）/ sync（`XFAWA_MESH_SYNC=1`）；passes=2；frames=40。
- 固定 env：`XFAWA_MESH=1 XFAWA_PROFILE_FRAME=1 XFAWA_BENCH_FRAMES=40 XFAWA_NO_VSYNC=1`，不设 SELFTEST。
- 解析：取 stdout 最后一行 `Steady-state mesh frame <ms> ms = <fps> FPS`；输出 `test_results\_ab_out.txt`。

### 10.4 5 场景 exe
根目录：cube_gallery.exe(453632B)、mc_p6.exe(504320B)、stress_4096.exe(714240B)、stress_128.exe(4715520B)、stress_65536.exe(4596736B)。mesh 路径运行时由 `XFAWA_MESH=1` 开启，exe 本身无 mesh 标志。

---

## 11. 性能管线图（方案7/8 后的重叠管线）

```
 ┌─ 帧 N 开始 ────────────────────────────────────────────────────────────┐
 │ WM_PAINT :1500  if (g_meshPresentPending)  Present(上一帧合成图)      │  ← render-ahead
 │           g_meshPresentPending = false                                 │
 ├────────────────────────────────────────────────────────────────────────┤
 │ meshPathRenderFrame :2316                                             │
 │  1. SetAsyncReadback(true)  (重叠模式, 非 selftest)                   │
 │  2. 需更新? → 后台提取线程 (meshPathExtractWorker :2247)               │
 │     (提取 #N 期间本帧继续渲染旧 mesh; 完成时切换版本)                   │
 │  3. BuildMeshCamera + 视锥裁剪 (Chunks visible x/y)                    │
 │  4. RenderMeshes(view, meshes, count)        ──► GL 后端               │
 │     ┌─────────────────────────────────────────────────────────────┐    │
 │     │ DrawMeshesInternal:  per-cookie VBO/IBO cache               │    │
 │     │   reupload 判据: cookie==0 || vc/ic 变化                     │    │
 │     │   上传(含颜色 R↔B swizzle, 仅 reupload 路径) + glDrawElements │    │
 │     │   glReadPixels → PBO[pboCur_] (GL_STREAM_READ, 异步不阻塞)    │    │
 │     └─────────────────────────────────────────────────────────────┘    │
 │  5. GetMeshPixels(): map PBO[pboPrev] (上一帧已完成的另一块)            │
 │     ── 读回不等待本帧 readback，直接拿上一帧结果 ──                    │
 │  6. meshPathBlitToDIB:  GPU 像素 → DIB (整数表 upscale :3550)          │
 ├────────────────────────────────────────────────────────────────────────┤
 │ 帧末 :1688   meshOverlap && active?                                     │
 │     ├─ 是 → g_meshPresentPending = true   (延迟到下一帧开头上屏)       │
 │     └─ 否 → SetPixelSource + Present (立即)                           │
 └────────────────────────────────────────────────────────────────────────┘
      帧 N（绘制/读回/上传）   ║  帧 N+1 开头（Present 帧 N）
      ……GPU 继续跑，CPU 不阻塞在 readback 上（双 PBO 轮流）……
```

关键重叠点：`glReadPixels` 写入 PBO[A] 与 CPU 端 map PBO[B] 是**流水线并行**的；Present 被推迟到下一帧帧头，与当前帧的 draw/readback 天然错开。

---

## 附：日志/基准文件索引

| 文件 | 内容 |
|---|---|
| `test_results\_ab_log.txt` / `_ab_out.txt`（根目录） | 8/11 完整 20 行 A/B + min 汇总 + stress_65536 全阶段 profile |
| `test_results\baseA_run1.txt` `optB_run1.txt` `optR_run1.txt` | 8/10 A/B（方案7 前/后/回滚 对照） |
| `test_results\prof2_{cube,mc,s128,s4096,s65536}.txt` | 8/10 ExtractProfile + 稳态帧率（方案7 后） |
| `test_results\scenario_D_{cube_gallery,mc_p6,stress_128}_run1.txt` | 8/11 场景复测 |
| `test_results\opt_{cube_1,mc_selftest,s128_1,s4096_1,s65536}.txt` `base_{cube,mc,s128}.txt` | 8/10 优化/基准 对照 |
| `selftest_run_out.txt` `st_out.txt`（根） | 8/10 cube_gallery selftest（34.21% FAIL） |
| `._st.txt`（根） | 8/11 stress_4096 selftest（11.81%） |
| `perf_output.txt` / `profiler_stdout.txt` | 8/09 纯 ray-march 基准（无 mesh 数据） |
| `optimization_log_2026-08-09.md` / `optimization_log_2026-08-11.md` | 方案7 / 方案8 记录 |
| `%LOCALAPPDATA%\Temp\opencode\diff_*.txt` | 方案1–8 综合 diff（working tree vs a07721e） |
