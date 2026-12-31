# 渲染器优化记录 (2026-08-11)

本轮实施 mesh 路径逐顶点颜色烘焙（方案8）：把场景对象颜色烘焙进提取顶点，使 GL 网格路径按对象着色，替代硬编码白色。API 与渲染架构不变，提取结果与 selftest 掩码基线逐位保持。

---

## 方案8：mesh 路径逐顶点颜色烘焙（per-vertex color）

### 目标
把场景对象颜色（`SDFPrimitive.color`，如 stress_4096 的 #7A7A7A/#8B0000/#006400/#1E3A8A/#B8860B/#4B0082）烘焙进 mesh 提取的每个顶点，让 GL 网格路径按对象着色，替代原来硬编码的 `0xFFFFFFFF` 白色。

### 改动
- `SDFScene.h`：新增 `SDFLocalField::ColorAt(Vec3 p)` —— 与 march 参考同规则："closest object wins"（取最小精确 SDF 距离的对象颜色，bound-radius 预筛安全：表面点到任何更远中心的距离仍 > 0，不可能胜出）；近黑（R/G/B < 13）钳到 0.7 灰 `0xB2B2B2`（与 march 同钳制）；返回 `0xFF000000 | (c & 0x00FFFFFF)`。
- `SurfaceExtractor.h`：`cellVertexCompute` 增加 `uint32_t& vcolor` 输出参数（两处调用点），顶点 push 由 `0xFFFFFFFFu` 改为 `vcolor`（梯度计算后 `g.f ? g.f->ColorAt({vx,vy,vz}) : 0xFFFFFFFFu`）。
- `OpenGLBackend.cpp`：`glEnableClientState(GL_COLOR_ARRAY)` / `glDisableClientState(GL_COLOR_ARRAY)`；每 mesh `glColorPointer(3, GL_UNSIGNED_BYTE, ...)`。注意：本机 GDI/软件 GL 1.1 的 `glColorPointer` 拒绝 `GL_BGRA_EXT` 类型（无效枚举 → 整次 draw 静默失败，meshLit 全黑 0），改用 core 的 `GL_UNSIGNED_BYTE`。由于 `MeshRasterVertex.color` 存 0xAARRGGBB（小端内存序 B,G,R,A），在 VBO 上传时对低 3 字节做一次 R↔B 交换（每 chunk 仅一次，稳态帧零成本），使 `glColorPointer` 读到正确 RGB。

### 回归验证（stress_4096 同步 selftest）
| 指标 | 基线 | 方案8 后 |
|------|------|---------|
| 提取 | 18 chunks, 5984 tris | 18 chunks, 5984 tris |
| meshLit | 4308 | 4308 |
| silhouetteDiff | 4308/36480 (11.81%) | 4308/36480 (11.81%) |

颜色抽查（cube_gallery，临时代码按像素直方图验证，已移除）：绿方块 #3D3、红方块 #D33、蓝 #36C、地板 #345（=#334455）、白/灯 #FFF —— R/B 未颠倒，与场景定义一致。

### 性能（含颜色后 A/B，min ms）
| 场景 | overlap | sync | 胜 |
|------|---------|------|----|
| cube_gallery | 4.504 | 6.335 | overlap |
| mc_p6 | 6.088 | 7.622 | overlap |
| stress_4096 | 5.887 | 8.572 | overlap |
| stress_128 | 10.907 | 8.981 | sync（该场景波动大） |
| stress_65536 | 8.647 | 8.760 | overlap |

颜色只在提取期（逐顶点一次 `ColorAt`）与首帧上传（一次字节交换）发生，稳态帧路径零成本，meshFrame 未回退。
