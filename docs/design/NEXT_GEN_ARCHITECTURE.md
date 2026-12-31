# Xraphics 下一代核心渲染架构设计（SDF + Mesh）

- 状态：已确认（决策 1/2/3 全部批准）
- 日期：2026-08-08
- 适用代码：`src/runtime/`（当前活跃运行时；`xraphics-1.1/1.2` 为历史快照，不在范围内）

---

## 0. 核心理念

Xraphics 的几何管线不是"Mesh 与 SDF 二选一"，而是：

```
SDF（数学描述 / 生成模型）
   │  少量参数，压缩表达，可编程生成
   ▼
Surface Extraction（DC 主 / Surface Nets 备）
   │  在需要时才执行
   ▼
Mesh（Vertex / Index / Normal / Material / AABB）
   │  高效的三角形表示
   ▼
Spatial Structure（Chunk + SpatialIndex + Frustum Culling + LOD）
   │  减少无意义处理
   ▼
GPU Rasterization（OpenGL / 未来 Vulkan）
   │
   ▼
Image
```

- **SDF 负责"计算换数据"**：模型以少量参数存储，不一开始就保存海量 vertex/index。
- **Mesh 负责"高效渲染"**：把 SDF 的昂贵逐像素 Ray March 改为一次提取 + 长期光栅化。
- **双路径保留**：Mesh 为主路径；Ray March 保留为 reference 与动态特效回退，二者共存而非二选一。
- **本架构服务于通用 Xraphics Scene**，不针对任何特定游戏写专项代码（Minecraft 仅作为压力测试 benchmark）。

---

## 1. 现状分析（源码事实）

### 1.1 当前 SDF 数据结构
- `RenderScene.h` 定义 `RenderObjectType`（Box=0…Mesh=7, MultiScene=10），但实际运行路径只用 `XRSceneObject`（`xfawa_winrt.cpp:147`）：`sceneType/pos/size/color/rotation`。
- GPU 侧 16-float 对象行（`OpenCLBackend.cpp:2109` UploadObjects）：`st,px,py,pz,sx,sy,sz,color,0,boundRadius,cosR,sinR,invSx,invSy,invSz,scaleMin`。
- SDF 公式存在**三份拷贝**：`OpenCLBackend.cpp:24-459` 内核字符串、`kernels/sd_sphere.cl`、`xfawa_winrt.cpp:1661` CPU 版。维护风险最高。

### 1.2 对象上传流程
- 语言侧 `x3d.*` 为静态 class 声明（`parser.cpp:783`），codegen（`xfawa_llvm_codegen.cpp:3476`）在**每帧循环体**内调用 `xr_add_scene_object`；`xr_begin_frame`（`xfawa_winrt.cpp:2786`）每帧清空重建。
- 每帧全量重建 + 每帧 `new float[objCount*16]` 全量上传，无缓存/脏标记。

### 1.3 OpenCL Kernel
- 单一大内核 `sd_render`（`OpenCLBackend.cpp:398`）：每像素 ≤48 步 ray march，每步 `sdSceneMultiImpl`（:160）O(N) 遍历全部对象；命中后 `sdNearestObj` O(N) + 4-tap 法线 + 12 步软阴影 + 4 步 AO。**每样本 O(N)，阴影/AO/法线再乘 N**。
- 独立 sd_normal/sd_shadow/sd_lighting 仅用于首次自检，运行路径不走。
- FSR1 EASU/RCAS 上采样内核已有（renderScale<1 时启用）。

### 1.4 双 CPU/GPU 渲染路径
- CPU 路径 `renderMultiPrimitiveFrame`（:2385）：内部分辨率硬封顶 240×180，8×8 瓦片多线程，frustum + scene AABB + 球预过滤。
- OpenCL 路径 `g_activeCompute->Render` → UploadObjects → `sd_render` 内核，全分辨率。
- 显示：DIB 合成（GDI 2D）→ OpenGL 纹理全屏四边形上屏（`OpenGLBackend.cpp:107` glBegin(GL_QUADS)）。

### 1.5 Mesh 现状
- **不存在真正 Mesh**。`sceneType=9` "mesh" 只是 box SDF（`xfawa_winrt.cpp:1689`）。全代码无 vertex/index buffer、无 glDrawArrays/glDrawElements。
- OpenGL 后端仅纹理显示。

### 1.6 可复用 / 应重写
**复用**：数学库（Vec3/Mat4/Frustum，含 `sphereInFrustum`/`rayMissesAABB`）、`IRenderBackend` 抽象与可插拔降级机制、OpenCL 初始化管理（InitCL/BuildKernels/CleanupCL）、FSR1 内核、各 SDF 数学公式（收敛为单一来源后）、CPU ray march（reference）。

**重写**：`sd_render` 单内核（拆分 field-eval）、每帧全量对象重建/上传（→ 持久化 Scene + 脏标记）、SDF 公式三份拷贝（→ 单一源）、240×180 封顶路径（→ reference）、新增 Surface Extraction / Mesh / Rasterization 整条管线。

### 1.7 性能基线
`PERFORMANCE_BASELINE.md`：7 对象、240×180、4 线程 CPU ≈ 5 FPS（每像素 ~13 步 × 7 对象）。OpenCL 在 768×480 内部分辨率仍受 O(N) 拖累。这是规模化的天花板，正是本架构要解决的。

---

## 2. 已确认决策

| # | 决策 | 选择 |
|---|------|------|
| 1 | 表面提取算法 | **Dual Contouring 为主（保留锐边），Surface Nets 为 fallback 选项** |
| 2 | IRenderBackend 改法 | **扩展 IRenderBackend，新增 mesh 光栅虚接口**（UploadMesh/DrawMesh/...），统一 OpenGL/OpenCL/Vulkan |
| 3 | 动态 API 范围 | **P7 纳入**：运行时对象增删/改参 API + 语言层可选新语法 |

---

## 3. 表面提取算法设计

### 3.1 算法对比结论
| 算法 | 锐边 | 三角数 | 水密 | UV | 实现成本 | 适用 |
|---|---|---|---|---|---|---|
| Marching Cubes | 差（抹圆） | 每 cell 1-2 | 好 | 易 | 中 | 平滑表面 |
| Naive Surface Nets | 差（略软） | 每 cell ≤1 | 好 | 易 | 低 | 平滑/低多边形 |
| **Dual Contouring** | **好（保留锐边）** | 每 cell 1 | 需保证 | 需参数化 | 高 | **本架构主选** |

本系统对象以 box/plane/capsule 等**带尖锐棱边的解析原语**为主，DC 通过 QEF 最小二乘在格子内保留特征。法线直接取 SDF 解析梯度（4-tap 已有），无需 Hermite 采样额外开销。

### 3.2 DC 管线要点
- 采样格：`cellSize` 建议 = 对象最小直径的 ~1/4（Minecraft 1×1 方块 → cell=0.25）。
- 每 cell：8 个角点求 SDF 符号 → 判定等值面穿越的 12 条边 → 每条穿越边求交点（线性插值）→ 收集交点的法线（SDF 梯度）→ QEF 最小二乘求解 cell 内单一顶点。
- QEF：`Σ|n·(v - p_i)|²` 最小化，用简单线性求解器（3×3 正规方程）即可；退化情形回退到交点平均值。
- 拓扑：按 cell 面组合三角形（每面最多 2 三角，复用 MC 查表思路但顶点来自 QEF）。
- **chunk margin**：chunk 带 1-cell 边距提取，生成后只保留内部三角形，保证相邻 chunk 无裂缝。
- 法线：生成时逐顶点从 SDF 梯度取，也可保留原始 4-tap 梯度作法线贴图。

### 3.3 Surface Nets fallback
- 每 cell 单顶点 = 穿越边交点的平均值，面中心三角化。实现简单、天然水密，作为平滑对象/低质量 LOD 的备选。

### 3.4 提取器接口
```cpp
enum class ExtractAlgo { DualContouring, SurfaceNets };
class ISurfaceExtractor {
public:
    virtual ~ISurfaceExtractor() = default;
    // field: chunk 局部求值器（只含与 chunk 重叠的对象）
    // out: 输出 Mesh（顶点/索引/包围盒/版本）
    virtual bool Extract(const SDFLocalField& field,
                         const ChunkRange& range,
                         Mesh& out) = 0;
};
```

---

## 4. 数据结构设计

```cpp
// ===== 模型层（语言侧 x3d 对象 → 这里）=====
struct SDFPrimitive {
    uint8_t sceneType;      // 2..9 复用现有映射（9=mesh 暂时保留为 box）
    Vec3 position, size;
    uint32_t color;
    float rotation;
    float boundRadius;
    // 预计算: cosRot/sinRot/invSx/invSy/invSz/scaleMin
};

struct SDFLocalField {
    const SDFPrimitive* prims;   // 只含与 chunk 重叠的对象
    int count;
    float Eval(Vec3 p) const;         // opSmoothUnion 聚合
    Vec3  Gradient(Vec3 p) const;     // 4-tap 梯度（DC 法线）
    Bounds worldBounds;
};

struct SDFModel {
    std::vector<SDFPrimitive> primitives;
    uint64_t version = 0;            // 任何修改 +1
    SpatialHashGrid grid;            // 均匀网格: cell → 对象索引
    Bounds worldBounds;
};

// ===== 网格层 =====
struct MeshVertex { float px,py,pz; float nx,ny,nz; uint32_t color; }; // 可选 u,v
struct Mesh {
    std::vector<MeshVertex> vertices;
    std::vector<uint32_t> indices;
    Bounds bounds;
    uint32_t chunkX, chunkY, chunkZ; // 归属 chunk
    uint64_t version;                // 重建版本
    ExtractAlgo algo;
};

// ===== 场景层 =====
struct Scene {
    SDFModel* model;
    std::unordered_map<uint64_t, Mesh> chunkMeshes;  // key = 3D chunk id
    std::vector<uint64_t> dirtyChunks;               // 待重建/重传
    IRenderBackend* backend;
    // backend-specific GPU mesh 句柄表（映射 chunk → GPUMeshHandle）
};

// ===== 空间加速 =====
struct SpatialHashGrid {
    float cellSize;
    std::unordered_map<int64_t, std::vector<uint32_t>> cells; // cell → 对象索引
};
```

---

## 5. 模块关系

```
xf 源 (x3d.box 静态声明)
   │ parser
   ▼
AST → LLVM codegen → xr_* 运行时调用
   │
   ▼
┌────────────────────────────────────────────────┐
│ XRScene (持久化, 替代每帧清空重建)             │
│   SDFModel ⇄ SpatialIndex ⇄ ChunkMesh[]        │
│   ⇄ dirtyChunks ⇄ (P7) 动态增删改 API          │
└───────┬──────────────────────────┬─────────────┘
        │ 提取                        │ 上传
        ▼                            ▼
   SurfaceExtractor             MeshUploader
   (DC/SN, CPU/OpenCL)          (OpenCL 生成 / OpenGL VBO)
        │                            │
        └──────────► GPU Raster (OpenGL/Vulkan)
                             │
                             ▼
                       合成/显示 (DIB+GL 纹理管线)
```

依赖方向：Scene → SDFModel → SDFLocalField；Scene → SurfaceExtractor → Mesh；Scene → IRenderBackend（上传/绘制）。

---

## 6. 数据流

### 6.1 静态对象（主路径，一次成本）
```
启动
 1. codegen 调用 xr_scene_add_object（静态常量）
 2. Scene 构建 SDFModel + SpatialIndex
 3. 全量提取：遍历所有 chunk → SurfaceExtractor → Mesh
 4. 上传：Scene → IRenderBackend::UploadMesh → GPU VBO/IBO
 5. 每帧：BeginFrame → 视锥裁剪收集可见 chunk → DrawMesh → Present
```

### 6.2 动态对象（局部成本）
```
P7 动态 API (xr_scene_set_object/xr_scene_remove_object/...)
 1. 修改 SDFModel.primitives + version++
 2. 更新 SpatialIndex（增删时）
 3. 计算受影响 chunk（对象 AABB 覆盖的 chunk）加入 dirtyChunks
 4. 仅重提取 dirtyChunks → Mesh
 5. 仅重传 dirtyChunks → GPU buffer
```

### 6.3 Ray March 回退（reference / 动态特效）
- 保持现有 CPU/OpenCL march 代码不变，仅把 SDF 求值收敛到共享源。
- 用于：reference 对照、极复杂/不适合 mesh 化的表面、实时变化 SDF、特效。

---

## 7. 生命周期

| 阶段 | SDFModel | 提取 | GPU Mesh | 每帧成本 |
|---|---|---|---|---|
| 窗口创建后首帧 | 构建 | 全量 | 全量上传 | 一次 |
| 摄像机移动 | 不变 | 0 | 0 | 仅光栅化 |
| 静态对象 | 不变 | 0 | 0 | 仅光栅化 |
| 动态修改（P7） | version++ | 仅脏 chunk | 仅脏 chunk | 局部 |
| 对象增删（P7） | +1/-1 + grid 更新 | 仅脏 chunk | 仅脏 chunk | 局部 |

---

## 8. CPU / GPU 职责

- **CPU**：Scene 管理、SDFModel、SpatialIndex 构建、dirty 判定、chunk 调度、LOD 决策、P7 动态 API。
- **OpenCL（compute）**：SDF field 求值 + surface extraction（逐 cell 并行）→ 输出 vertex/index 数据。可选保留 march 回退。
- **OpenGL（display + raster）**：VBO/IBO 上传、mesh 光栅化（深度缓冲）、FSR 后处理、纹理合成显示。
- **Vulkan（未来）**：同一 IRenderBackend 抽象下的独立后端，compute+raster 合一。

---

## 9. 显存策略

- SDF 参数常驻 CPU，极小（每对象 ~64B；262144 对象 ≈ 16MB）。
- 只上传"当前可见 + 近距"的 chunk mesh；按距离 LOD 选择与淘汰（LRU / 距离阈值）。
- GPU buffer 池化复用（对齐现有 `objBufferCapacity_` 扩容模式）。
- 理念："计算换数据"——Mesh 需要显存，但只在需要时生成上传，而非全量常驻。

---

## 10. 缓存策略

- **Model 级**：version 比对，未变则提取层零工作。
- **Chunk 级**：dirtyChunks 集合；只重建/重传脏 chunk。
- **CPU Mesh 缓存**：保留在 Scene，供 reference 与重传。
- **GPU Mesh 池**：按 chunk 持有 VBO/IBO，LRU 淘汰。

---

## 11. 动态更新策略

- 粒度 = chunk（建议 16³ cell，带 1-cell margin）。
- 修改 → dirtyChunks → 重提取 → 重上传，边界无裂缝。
- P7 运行时 API 草案：
  - `xr_scene_add_object(sceneType, px,py,pz, sx,sy,sz, color, rotation)`
  - `xr_scene_remove_object(handle)`
  - `xr_scene_set_object(handle, field, value)`（改参）
  - 语言层可选语法：`x3d` 对象句柄 + 字段赋值（设计确认后定语法细节）

---

## 12. 分阶段迁移方案（每阶段独立验证、可回退）

| 阶段 | 内容 | 交付物 | 验证 |
|---|---|---|---|
| P0 | 冻结现状，记录 7 基准截图/耗时 | 基线报告 | §7.4 六场景 + OpenCL 自检 |
| P1 | 3 份 SDF 公式收敛为单一共享源（CL 与 CPU 同源），行为不变 | 单一 SDF 源 | 全基准回归 + 自检全 PASS |
| P2 | 新增 SDFModel/SpatialIndex/Mesh/Scene 数据结构 + 持久化 Scene（先仅存参数，替换每帧清空重建） | 数据结构可用 | 运行无行为变化 |
| P3 | CPU 版 DC + Surface Nets（双实现可切换），SDFModel→Mesh | 提取器 + 单测（box/球/复合） | 与 CPU ray march 轮廓对照、三角数/水密性检查 |
| P4 | DC 提取移入 OpenCL 内核，并行逐 cell | GPU 提取 | CPU vs OpenCL 提取结果一致 |
| P5 | IRenderBackend 增加 mesh 光栅接口；OpenGL 端 VBO/IBO 光栅化 | 真 Mesh 渲染 | 同一场景 mesh vs march 像素对照（容差） |
| P6 | XRScene 接入运行时：启动全量提取、脏 chunk 局部更新、视锥裁剪、按距离 LOD/淘汰 | 下一代主路径 | Minecraft 256×4×256 压力测试（仅 benchmark） |
| P7 | 运行时动态 API + 语言层可选新语法 | 动态场景 | 动画/交互场景回归 |
| P8 | Vulkan 后端预留（同一抽象） | — | — |

约束遵守：不改 CMake 配置（§3.2）、底层变更先汇报（§1.1）、CPU reference 对照（§7.1）、7.4 基准回归。

---

## 13. 风险与缓解

| 风险 | 缓解 |
|---|---|
| SDF 三份拷贝漂移 | P1 单源重构先行，行为不变回归 |
| DC 非流形/裂缝 | chunk margin + 每 chunk 独立校验 + 单测 |
| 破坏性接口变更（IRenderBackend） | 已获批准（决策 2）；接口扩展向后兼容旧实现（default 返回 false） |
| 提取性能 | P4 OpenCL 并行化；chunk 级并行 + cell 级并行两层 |
| 与现有 march 行为差异 | CPU reference 像素对照作为回归门禁 |
