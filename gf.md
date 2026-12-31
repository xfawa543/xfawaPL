Xraphics 目前已经完成第一阶段验证，现在不要继续直接写代码，而是帮助我完善整个项目的长期架构。

目前情况：

- CPU Ray March 已经完成。
- OpenGL Backend 已完成，只负责创建上下文、上传纹理(glTexSubImage2D)、绘制全屏四边形、SwapBuffers。
- 已验证 OpenGL 不是当前性能瓶颈。
- FPS 基本与像素数量成正比，说明瓶颈主要在 CPU Ray March。
- 已尝试多项 CPU 优化，继续优化收益已经越来越小。
- 后续决定引入 OpenCL 作为 GPU Compute Backend。
- OpenGL 今后仅负责显示。
- CPU Backend 永远保留，作为 Reference Backend，用于验证 GPU 输出是否正确。

现在不要继续优化某一个函数，而是帮助我完善整个 Xraphics 的开发体系。

需要完成以下内容：

==========================
一、Backend 架构
==========================

帮助设计 Backend 架构。

要求：

CPU Backend（Reference）

OpenCL Backend（Compute）

OpenGL Backend（Display）

未来支持：

Vulkan Backend

所有 Backend 必须完全独立。

Renderer 不允许直接依赖任何 Backend。

以后新增 Backend 不允许修改 Renderer。

Backend 必须可插拔。

==========================
二、CPU Reference
==========================

CPU Backend 永远保留。

任何 GPU 功能迁移完成以后，都必须支持：

CPU 输出

GPU 输出

自动比较：

颜色

距离

法线

阴影

方便以后 Debug。

==========================
三、OpenCL 迁移计划
==========================

不要一次迁移整个 Ray March。

请制定分阶段迁移计划。

例如：

第一阶段
sdSphere

第二阶段
sdBox

第三阶段
sdPrimitive

第四阶段
sdSceneMulti

第五阶段
Normal

第六阶段
Shadow

第七阶段
Lighting

最后迁移：

Ray March 主循环。

每完成一个阶段，都必须可以独立测试。

==========================
四、Benchmark
==========================

建立固定 Benchmark。

例如：

Benchmark A
10 Sphere

Benchmark B
100 Sphere

Benchmark C
复杂 SDF

Benchmark D
压力测试

每次修改以后自动输出：

Frame Time

FPS

CPU 时间

GPU 时间

RayMarch 时间

Upload 时间

Memory

方便以后判断优化是否真正有效。

==========================
五、Regression Test
==========================

建立固定测试场景。

以后所有优化都必须经过：

画面一致

FPS 不下降

内存不增加

没有新增 Bug

否则不能合并。

==========================
六、Backend 接口规范
==========================

设计统一 Backend 接口。

例如：

Init()

Shutdown()

BeginFrame()

Render()

EndFrame()

Present()

GetCapabilities()

GetMemoryUsage()

GetPerformanceInfo()

以后所有 Backend 都必须实现这一套接口。

==========================
七、开发原则
==========================

请整理 Xraphics 的长期开发原则。

例如：

CPU 永远存在。

CPU 是唯一 Reference。

OpenGL 永远只负责显示。

OpenCL 永远负责计算。

Renderer 不依赖 Backend。

Backend 必须可插拔。

任何 GPU 输出都必须可以和 CPU Reference 对照验证。

任何优化都必须经过 Benchmark。

任何新功能都必须可以单独测试。

==========================
八、Roadmap
==========================

请重新整理未来开发路线。

例如：

CPU Backend

↓

OpenGL Backend

↓

OpenCL Compute

↓

FSR/CAS

↓

LOD

↓

Hybrid Rendering

↓

Vulkan Backend

请按照：

工作量

预期收益

风险

优先级

整理成完整 Roadmap。

==========================
九、设计文档
==========================

请帮我整理以下文档：

DESIGN.md
整体架构设计

BACKEND_RULES.md
Backend 开发规范

ROADMAP.md
开发路线

BENCHMARK.md
性能测试规范

REGRESSION.md
回归测试规范

DEVELOPMENT_CONSTRAINTS.md
长期开发约束

不要直接开始写代码，而是先帮助我建立一套长期可维护、可扩展的 Xraphics 架构，为后续 OpenCL、FSR、Vulkan 做准备。

十、兼容性原则

CPU Backend 必须永远可运行。

GPU Backend 允许缺失。

任何平台都必须至少能够使用 CPU Backend 正常运行。

OpenCL、OpenGL、Vulkan 等 Backend 都属于可选模块，而不是 Xraphics 的核心依赖。