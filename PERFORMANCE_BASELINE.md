# xfawaPL 1.0.0-a.18 性能基准报告

## 测试环境

| 项目 | 值 |
|------|-----|
| 日期 | 2026-07-28 |
| OS | Windows (win32) |
| CPU | Intel Core i3-5010U @ 2.10GHz (2核4线程) |
| 内存 | 4 GB |
| GPU | Intel HD Graphics 5500 (1 GB 共享显存) |
| 编译器 | xfawac 1.0.0-a.18 -O1 Release |
| 测试场景 | perf_benchmark.xf (1280×720, 7个3D对象 + 摄像机) |

## 渲染架构

| 参数 | 值 |
|------|-----|
| 渲染方式 | CPU SDF 光线步进 + IRendererBackend 接口 |
| 显示后端 | OpenGLBackend (继承 IRendererBackend) |
| 渲染分辨率 | 320×240（内部），窗口 1280×720 |
| 瓦片大小 | 8×8 pixels |
| 线程数 | hardware_concurrency() = 4 |
| 视锥裁剪 | 启用 (Frustum culling) |
| 包围球预过滤 | 启用 |

## 测试场景详情

| 对象 | 预设 | 位置 | 尺寸 | 颜色 |
|------|------|------|------|------|
| box1 | x3d.box | (0,0,0) | (2,2,2) | #FF8800 |
| sphere1 | x3d.sphere | (4,0,0) | (2,2,2) | #00FF00 |
| cylinder1 | x3d.cylinder | (-4,0,0) | (2,2,2) | #0088FF |
| capsule1 | x3d.capsule | (0,4,0) | (2,2,2) | #FF00FF |
| cone1 | x3d.cone | (0,-4,0) | (2,2,2) | #FFFF00 |
| torus1 | x3d.torus | (4,4,0) | (2,2,2) | #00FFFF |
| plane1 | x3d.plane | (0,-2,0) | (20,20,20) | #888888 |

## 性能数据

### 内存占用

| 指标 | 值 |
|------|-----|
| 进程内存 (Mem) | **44.43 MB** (稳定，±0.04MB) |
| 工作集 (Working Set) | ~6397 MB (虚拟内存，含 OpenGL 映射) |
| EXE 文件大小 | 261 KB |
| xraphics.lib | 3,684 KB |
| 编译器 xfawac.exe | 54,160 KB |

### CPU 占用

| 指标 | 值 |
|------|-----|
| CPU 累计 (10s) | 25.63% |
| CPU 平均速率 | ~2.56%/s (单核) |
| 线程数 | 11-14 (动态) |
| Handle 数 | 225-227 |

### GPU 占用

| 指标 | 值 |
|------|-----|
| GPU 使用率 | 仅纹理上传，无直接 GPU 计算 |
| 显存 | 共享系统内存 (Intel HD 5500) |

### 渲染性能

| 指标 | 值 |
|------|-----|
| 内部渲染分辨率 | 320×240 (76,800 像素) |
| 窗口分辨率 | 1280×720 (921,600 像素) |
| 放大倍数 | 4× |
| 瓦片数 | 40×30 = 1200 |
| 每帧 SDF 调用 | 7对象 × (1 SDF + 4 法线) = ~35 次 |

## 架构变更 (vs 旧版本)

### 新增: IRendererBackend 接口

```
用户代码 → parser/AST → xr_add_scene_object → CPU SDF → 像素缓冲 → IRendererBackend::display → OpenGL
```

| 组件 | 说明 |
|------|------|
| `IRendererBackend` | 纯虚接口: init/display/onResize/cleanup/getName |
| `OpenGLBackend` | 继承 IRendererBackend, OpenGL 纹理显示 |
| `RenderScene.h` | RenderObject/RenderCamera/RenderScene IR 类型 |
| `Vec3.h` / `Mat4.h` | 数学类型 |
| `Frustum.h` | 视锥体裁剪 |

### 新增: 视锥体裁剪 (Frustum Culling)

- 从摄像机 view×projection 矩阵提取 6 个裁剪平面
- 每个对象做包围球-平面测试
- 视锥外对象完全跳过 SDF 计算
- 目标: 减少不必要的 SDF 调用

### 目录结构

```
src/runtime/xraphics/
  renderer/
    IRendererBackend.h          ← 纯虚接口
    opengl/
      OpenGLBackend.h           ← OpenGL 后端声明
      OpenGLBackend.cpp         ← OpenGL 后端实现
  scene/
    RenderScene.h               ← 渲染场景 IR 类型
  math/
    Vec3.h                      ← 3D 向量
    Mat4.h                      ← 4×4 矩阵
    Frustum.h                   ← 视锥体
```

## 优化措施 (a.18 已应用)

1. **视锥体裁剪**: 跳过视锥外对象
2. **包围球预过滤**: 跳过明显远处的对象
3. **预计算常量**: cosRot/sinRot/invSx/invSy/invSz/scaleMin/boundRadius
4. **__forceinline**: 所有热路径函数
5. **瓦片并行**: 8×8 瓦片多线程渲染
6. **降分辨率**: 多物体场景 240×180

## 文件清单

- `examples/perf_benchmark.xf` - 性能测试场景源码
- `perf_benchmark.exe` - 编译后可执行文件 (261 KB)
- `test_results/perf_collect.ps1` - 性能采集脚本
- `test_results/perf_log.csv` - 原始采集数据
- `PERFORMANCE_BASELINE.md` - 本报告
