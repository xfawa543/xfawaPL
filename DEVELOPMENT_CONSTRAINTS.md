# xfawaPL 开发约束规则

## 文档约束来源

本文件记录了 xfawaPL 开发过程中必须遵守的约束规则，来源于以下文档：
- `SYNTAX_REFERENCE.md` - 语法参考文档
- `test_fb.md` - 测试与发布守则
- `mods_system_features.md` - Mods 系统功能文档
- `lang_info.md` - 语言信息文档
- `docs/design/DESIGN.md` - Xraphics 整体架构设计
- `docs/design/BACKEND_RULES.md` - Backend 开发规范
- `docs/design/ROADMAP.md` - 开发路线图
- `docs/design/BENCHMARK.md` - 性能测试规范
- `docs/design/REGRESSION.md` - 回归测试规范

---

## 一、核心约束规则

### 1.1 破坏性更改汇报机制

**规则**: 任何底层或不对旧版本支持的破坏性更改，必须向用户汇报，经用户同意后方可执行。

**涉及范围**:
- 编译器内核修改（mods识别内核、Xraphics渲染器）
- LLVM后端修改
- 语法结构变更
- 版本号主版本号变更（不向下兼容）

### 1.2 构建输出监控

**规则**: 运行构建命令时，输出必须写入专门的文件，并持续监控至少1分钟，直到确认编译完成。

**处理流程**:
1. 构建输出写入专门文件
2. 持续监控输出文件（至少1分钟）
3. 确认编译完成后才能继续
4. 如果报错则修复
5. 如果问题涉及底层，必须汇报用户

---

## 二、版本管理约束

### 2.1 版本号规则

**格式**: `<主版本号>.<次版本号>.<修订号>-<版本标识>.<序列号>`

**示例**: `1.0.0-alpha.0`

**更新规则**:
- **主版本号**: 大改动、破坏性更改时加一（不向下兼容）
- **次版本号**: 向下兼容的功能性更新时加一
- **修订号**: 向下兼容的问题修复时加一
- **版本标识**: `-alpha`（内部预览）、`-beta`（测试版）、`-rc`（候选发布版）
- **序列号**: 从0开始，版本标识变更后清零

**特殊标识**: 愚人节版本标签 `-fool`、`-joke`、`-prank`

### 2.2 Mods 内核版本规则

**格式**: `mods-<版本标识>-<主版本号>.<次版本号>.<修订号>`

**示例**: `mods-a-1.0.2`

- `mods`: 固定名称
- `a`: alpha版本标识（beta为`b`，正式版无标识）

### 2.3 发布准备守则

**更新日志格式**:
```markdown
# xfawa/Compiler 更新日志
# xfawa/Compiler Update Log

# 版本 x.x.x-标识.x (代号中文 / 代号英文)

## x.x.x-标识.x 更新内容
## x.x.x-标识.x Update Content

   1. **新增内容**
   1. **Additions**
      - 1. 中文描述 / English description
   2. **修复内容**
   2. **Fixes**
      - 1. 中文描述 / English description
   3. **优化内容**
   3. **Optimizations**
      - 1. 中文描述 / English description
   4. **严重问题修复**
   4. **Major Bug Fixes**
      - 1. 中文描述 / English description
```

---

## 三、测试约束

### 3.1 测试场景要求

底层代码修改必须在测试环境中测试，确保不引入新问题。

**测试场景包括**:
- 基础功能测试
- 性能测试
- 安全测试
- 兼容性测试

**错误情况测试**:
- 输入错误
- 输出错误
- 内存错误
- 系统错误

### 3.2 编译约束

1. xfawa使用cmake构建，需要在cmake构建目录下进行编译
2. LLVM使用MSVC构建，在编译编译器时需要配置MSVC的cmake
3. **不允许私自更改cmake配置**

---

## 四、语法约束

### 4.1 基础语法规则

- **无分号设计**: xfawaPL 不需要分号结尾
- **main函数**: 程序入口点，名称具有特殊意义
- **代码块限制**: 一个代码块内不能定义两个同级函数
- **显式类型声明**: 建议使用显式类型声明（隐式类型会产生编译警告）

### 4.2 整数范围

整数字面量有效范围为 **0 到 2147483647**（负数通过一元减号实现）

### 4.3 命名空间约束

**保留命名空间**（用户无法使用）:
- `core` - 核心功能
- `sys` - 系统功能
- `runtime` - 运行时功能
- `compiler` - 编译器功能
- `internal` - 内部功能
- `builtin` - 内置功能
- `std` - 标准库
- `ext` - 扩展功能
- `lib` - 库功能

**限制**:
- 不能使用保留命名空间
- 不能使用多级命名空间（如 `pub:xxx:xxx`）

---

## 五、Mods 系统约束

### 5.1 语法添加限制

- 单个 mod 最多添加 **256 个自定义语法**
- 语法名称必须唯一

### 5.2 Mod 导入规则

如果编译的代码没有导入 mod，则跳过 mod 检查步骤直接编译。

### 5.3 冲突处理

当多个 mod 尝试修改同一关键字时，会产生冲突，需要检测并处理。

---

## 六、当前版本信息

- **编译器版本**: 1.0.0-a.18 (LLVM后端)
- **Mods识别内核版本**: mods-a-1.0.2
- **LLVM后端状态**: 持续维护
- **C后端状态**: 已移除
- **Xraphics渲染器**: CPU SDF光线步进 + OpenGL纹理显示后端

---

## 七、Xraphics 渲染性能基准（Performance Baseline）

### 7.1 架构约束
- **Backend 分离**：Compute（CPU/OpenCL）与 Display（OpenGL/GDI）分离。详细规范见 `docs/design/DESIGN.md`
- **CPU 永远为 Reference**：所有 GPU Backend 必须通过 CPU 逐像素验证。详细规范见 `docs/design/BACKEND_RULES.md`
- **GDI 与 OpenGL 不能共存于同一窗口 DC**：所有渲染（2D GDI + 3D SDF）必须先渲染到缓存 DIB section，再通过 `xr_gl_paint` 上传为 OpenGL 纹素
- **多物体统一场景**：同一 window 块内所有 x3d 对象共享一个 scene canvas（sceneType=10），通过 `xr_add_scene_object` API 添加，而非各自创建独立 canvas
- **每帧清除并重建**：`xr_begin_frame` 清除所有 sceneObjects，由 codegen 生成的 `xr_add_scene_object` 调用重新填充

### 7.2 SDF 渲染性能标准
| 指标 | 基准值 | 说明 |
|------|--------|------|
| SDF_MAX_ITER | 40 | 光线步进最大迭代次数 |
| SDF_EPSILON | 0.003 | 命中阈值 |
| 内部分辨率上限 | 240×180 | 多物体场景 |
| 瓦片大小 | 8×8 | TILE_SIZE_3D |
| 步进因子 | 0.65 | d * 0.65（质量与性能平衡） |

### 7.3 必须保持的优化
1. **Scene AABB 早期光线剔除**：rayMissesAABB 跳过场景包围盒外的光线
2. **包围球预过滤**：`sdSceneMulti` 中用距离平方跳过明显远处的对象
3. **Per-object 常量预计算**：`cosRot`、`sinRot`、`invSx`、`invSy`、`invSz`、`scaleMin`、`boundRadius`
4. **命中点颜色/法线优化**：先找最近对象（N次SDF），再用预计算值做 4 次法线估算（共 N+4 次，而非 4×N 次）
5. **热路径 `__forceinline`**：`sdSphere`、`sdBox`、`sdCapsule`、`sdPrimitive`、`sdSceneMulti`、`opSmoothUnion`、`fastInvSqrt`、所有 `vec3_*` 函数、`rayMissesAABB`
6. **opSmoothUnion 正确性**：`d1*h + d2*(1-h)`（mix(d2, d1, h)），**不可**使用 `d2*h + d1*(1-h)`

### 7.4 基准测试
修改 Xraphics 渲染器后必须通过以下测试：
1. `test_3d_canvas.xf`（#1）：box + sphere 同场景渲染
2. `test_x3d_all_presets.xf`（#2）：8种3D预设全部渲染
3. `test_api_camera_loop.xf`（#3）：摄像机+输入+循环
4. `animation_demo.xf`（#4）：动画系统
5. `xraphics_demo.xf`（#5）：2D+3D混合
6. `free_roam_scene.xf`（#6）：第一人称漫游

详细的 Benchmark 和 Regression 规范见：
- `docs/design/BENCHMARK.md`
- `docs/design/REGRESSION.md`

---

## 八、操作流程总结

### 修改代码时:
1. 判断是否涉及底层或破坏性更改
2. 如果是，向用户汇报并等待同意
3. 执行修改

### 构建编译时:
1. 运行构建命令，输出写入专门文件
2. 持续监控输出文件（至少1分钟）
3. 确认编译完成
4. 如有报错则修复，涉及底层则汇报

### 发布准备时:
1. 更新版本号（遵循版本号规则）
2. 更新更新日志（遵循格式要求）
3. 确保所有版本号同步更新

---

## 九、Xraphics 开发原则与路线图

### 9.1 长期开发原则

1. **CPU 永远存在** — CPU Backend 是所有平台的最低保障
2. **CPU 是唯一 Reference** — 所有 GPU 输出必须与 CPU 逐像素对照验证
3. **OpenGL 永远只负责显示** — 不参与任何 SDF 计算
4. **OpenCL 永远只负责计算** — 显示委托给 OpenGL
5. **Renderer 不依赖 Backend** — 通过 IRenderBackend 接口解耦
6. **Backend 必须可插拔** — 新增 Backend 不允许修改 Renderer
7. **GPU Backend 允许缺失** — 平台无法使用 GPU 时自动降级到 CPU
8. **任何 GPU 输出都必须可以和 CPU Reference 对照验证**
9. **任何优化都必须经过 Benchmark** — 见 `docs/design/BENCHMARK.md`
10. **任何新功能都必须可以单独测试** — 见 `docs/design/REGRESSION.md`

### 9.2 路线图总览

```
Phase 1: CPU Backend          ✅ 已完成
Phase 2: OpenGL Display       ✅ 已完成
────────────────────────────────────
Phase 3: OpenCL Compute       ← 当前阶段 (7个子阶段)
Phase 4: FSR / CAS            (依赖 Phase 3)
Phase 5: LOD / Hybrid         (依赖 Phase 3+4)
Phase 6: Vulkan Backend       (依赖 Phase 3~5)
```

### 9.3 OpenCL 迁移计划（7 子阶段）

| 阶段 | 内容 | 工作量 | 验证方式 |
|------|------|--------|----------|
| P3.1 | sdSphere → OpenCL Kernel | 1 天 | 100 随机输入点比较 |
| P3.2 | sdBox → OpenCL Kernel | 1 天 | 100 随机输入点比较 |
| P3.3 | sdPrimitive (8种原语) → OpenCL | 3 天 | 每种原语 100 点比较 |
| P3.4 | sdSceneMulti (多物体 SDF) → OpenCL | 3 天 | 场景级 SDF 值比较 |
| P3.5 | Normal Estimation (4-tap) → OpenCL | 2 天 | 法线 1° 容差 |
| P3.6 | Soft Shadow (12步) → OpenCL | 3 天 | 阴影值 0.01 容差 |
| P3.7 | Shading (完整像素着色) → OpenCL | 5 天 | 逐像素 RGB 比较 |

详细说明见 `docs/design/ROADMAP.md`。

### 9.4 FSR / LOD / Vulkan

| 阶段 | 内容 | 前置条件 | 优先级 |
|------|------|----------|--------|
| Phase 4 | FSR/CAS 上采样 | Phase 3 完成 | ★★★☆☆ |
| Phase 5 | LOD + Hybrid Rendering | Phase 3+4 完成 | ★★☆☆☆ |
| Phase 6 | Vulkan Backend | Phase 3~5 完成 | ★☆☆☆☆ |

---

**确认时间**: 2026-05-26 / 2026-07-30
**确认状态**: 已更新路线图
