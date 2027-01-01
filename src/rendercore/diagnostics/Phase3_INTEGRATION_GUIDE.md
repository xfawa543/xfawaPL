# Phase 3 集成指南：渲染阶段接入

本文档说明如何将渲染阶段跟踪系统集成到现有的 xraphics 代码中。

## 概述

Phase 3 提供了 `RenderStageTracker` 类，用于跟踪渲染阶段的执行、计时和错误处理。本指南展示如何在实际的渲染代码中集成这些功能。

## 核心组件

### 1. RenderStageTracker

主要的渲染阶段跟踪器，提供：
- 阶段开始/结束跟踪
- 自动计时
- 错误处理
- 阶段跳过
- 帧管理

### 2. ScopedRenderStage

RAII 辅助类，自动管理阶段的开始和结束。

### 3. FrameTracker

管理多个帧的跟踪器，自动清理旧帧。

## 集成步骤

### 步骤 1：包含头文件

在需要渲染阶段跟踪的文件中：

```cpp
#include "diagnostics/RenderStageTracker.h"
#include "diagnostics/Diagnostics.h"

using namespace xraphics::diagnostics;
```

### 步骤 2：创建帧跟踪器

在渲染循环或渲染管理类中：

```cpp
class RenderManager {
private:
    FrameTracker frameTracker_;
    
public:
    void RenderFrame() {
        // 开始新帧
        RenderStageTracker& tracker = frameTracker_.BeginFrame();
        
        // ... 渲染代码 ...
        
        // 结束帧
        tracker.EndFrame();
        
        // 清理旧帧（可选）
        frameTracker_.CleanupOldFrames(10);
    }
};
```

### 步骤 3：集成到 OpenGLBackend

#### 3.1 修改 OpenGLBackend.h

```cpp
#include "diagnostics/RenderStageTracker.h"

class OpenGLBackend : public IRenderBackend {
private:
    xraphics::diagnostics::FrameTracker frameTracker_;
    uint64_t currentFrameNumber_ = 0;
    
public:
    // ... 现有代码 ...
};
```

#### 3.2 修改 OpenGLBackend.cpp - Init()

```cpp
bool OpenGLBackend::Init(XrWindowHandle window, const RenderConfig& config) {
    // 使用诊断系统记录后端初始化
    DiagnosticIntegration::LogBackendInit("OpenGL", false);
    
    // ... 现有初始化代码 ...
    
    bool success = /* 初始化逻辑 */;
    
    if (success) {
        DiagnosticIntegration::LogBackendInit("OpenGL", true);
    } else {
        DiagnosticIntegration::LogBackendInit("OpenGL", false, "Initialization failed");
    }
    
    return success;
}
```

#### 3.3 修改 OpenGLBackend.cpp - BeginFrame()

```cpp
void OpenGLBackend::BeginFrame() {
    // 开始新帧跟踪
    auto& tracker = frameTracker_.BeginFrame();
    currentFrameNumber_ = tracker.GetFrameNumber();
    
    tracker.BeginStage(xraphics::diagnostics::RenderStage::BEGIN_FRAME);
    
    // ... 现有的 BeginFrame 代码 ...
    
    tracker.EndStage(xraphics::diagnostics::RenderStage::BEGIN_FRAME);
}
```

#### 3.4 修改 OpenGLBackend.cpp - Render()

```cpp
void OpenGLBackend::Render(const RenderView& view, const std::vector<RenderObject>& objects) {
    auto& tracker = frameTracker_.GetCurrentTracker();
    
    // SceneUpdate 阶段
    tracker.BeginStage(xraphics::diagnostics::RenderStage::SCENE_UPDATE);
    // ... 场景更新代码 ...
    tracker.EndStage(xraphics::diagnostics::RenderStage::SCENE_UPDATE);
    
    // ResourceUpdate 阶段
    tracker.BeginStage(xraphics::diagnostics::RenderStage::RESOURCE_UPDATE);
    // ... 资源更新代码 ...
    tracker.EndStage(xraphics::diagnostics::RenderStage::RESOURCE_UPDATE);
    
    // SDFRender 阶段
    tracker.BeginStage(xraphics::diagnostics::RenderStage::SDF_RENDER);
    bool sdfSuccess = RenderSDFObjects(view, objects);
    if (sdfSuccess) {
        tracker.EndStage(xraphics::diagnostics::RenderStage::SDF_RENDER);
    } else {
        tracker.EndStageWithError(xraphics::diagnostics::RenderStage::SDF_RENDER,
                                 xraphics::diagnostics::XR_SDF_RENDER_FAILED,
                                 "SDF rendering failed");
    }
    
    // MeshRender 阶段
    tracker.BeginStage(xraphics::diagnostics::RenderStage::MESH_RENDER);
    bool meshSuccess = RenderMeshesInternal(view, objects);
    if (meshSuccess) {
        tracker.EndStage(xraphics::diagnostics::RenderStage::MESH_RENDER);
    } else {
        tracker.EndStageWithError(xraphics::diagnostics::RenderStage::MESH_RENDER,
                                 xraphics::diagnostics::XR_MESH_RENDER_FAILED,
                                 "Mesh rendering failed");
    }
}
```

#### 3.5 修改 OpenGLBackend.cpp - Present()

```cpp
void OpenGLBackend::Present(XrSurfaceHandle surface, int destX, int destY, int destW, int destH) {
    auto& tracker = frameTracker_.GetCurrentTracker();
    
    // Present 阶段
    tracker.BeginStage(xraphics::diagnostics::RenderStage::PRESENT);
    
    // ... 现有的 Present 代码 ...
    
    bool presentSuccess = /* Present 逻辑 */;
    if (presentSuccess) {
        tracker.EndStage(xraphics::diagnostics::RenderStage::PRESENT);
    } else {
        tracker.EndStageWithError(xraphics::diagnostics::RenderStage::PRESENT,
                                 xraphics::diagnostics::XR_PRESENT_FAILED,
                                 "Present failed");
    }
}
```

#### 3.6 修改 OpenGLBackend.cpp - EndFrame()

```cpp
void OpenGLBackend::EndFrame() {
    auto& tracker = frameTracker_.GetCurrentTracker();
    
    // EndFrame 阶段
    tracker.BeginStage(xraphics::diagnostics::RenderStage::END_FRAME);
    
    // ... 现有的 EndFrame 代码 ...
    
    tracker.EndStage(xraphics::diagnostics::RenderStage::END_FRAME);
    
    // 结束帧跟踪
    tracker.EndFrame();
    
    // 清理旧帧（可选）
    frameTracker_.CleanupOldFrames(10);
}
```

### 步骤 4：集成到 CPUBackend

CPUBackend 的集成方式类似：

```cpp
#include "diagnostics/RenderStageTracker.h"

class CPUBackend : public IRenderBackend {
private:
    xraphics::diagnostics::FrameTracker frameTracker_;
    
public:
    void BeginFrame() override {
        auto& tracker = frameTracker_.BeginFrame();
        tracker.BeginStage(xraphics::diagnostics::RenderStage::BEGIN_FRAME);
        // ... 现有代码 ...
        tracker.EndStage(xraphics::diagnostics::RenderStage::BEGIN_FRAME);
    }
    
    void Render(const RenderView& view, const std::vector<RenderObject>& objects) override {
        auto& tracker = frameTracker_.GetCurrentTracker();
        
        // SDF 渲染（CPU 后端的主要渲染方式）
        tracker.BeginStage(xraphics::diagnostics::RenderStage::SDF_RENDER);
        bool success = RenderSDF(view, objects);
        if (success) {
            tracker.EndStage(xraphics::diagnostics::RenderStage::SDF_RENDER);
        } else {
            tracker.EndStageWithError(xraphics::diagnostics::RenderStage::SDF_RENDER,
                                     xraphics::diagnostics::XR_SDF_RENDER_FAILED,
                                     "CPU SDF rendering failed");
        }
    }
    
    void EndFrame() override {
        auto& tracker = frameTracker_.GetCurrentTracker();
        tracker.BeginStage(xraphics::diagnostics::RenderStage::END_FRAME);
        // ... 现有代码 ...
        tracker.EndStage(xraphics::diagnostics::RenderStage::END_FRAME);
        tracker.EndFrame();
    }
};
```

### 步骤 5：集成到主渲染循环 (xfawa_winrt.cpp)

在主渲染循环中集成阶段跟踪：

```cpp
#include "diagnostics/RenderStageTracker.h"

// 在全局或类成员中
static xraphics::diagnostics::FrameTracker g_frameTracker;

void RenderLoop() {
    while (running) {
        // 开始新帧
        auto& tracker = g_frameTracker.BeginFrame();
        uint64_t frameNumber = tracker.GetFrameNumber();
        
        // WM_PAINT 处理
        tracker.BeginStage(xraphics::diagnostics::RenderStage::BEGIN_FRAME);
        // ... 现有的 WM_PAINT 代码 ...
        tracker.EndStage(xraphics::diagnostics::RenderStage::BEGIN_FRAME);
        
        // Mesh 渲染
        if (meshPathEnabled) {
            tracker.BeginStage(xraphics::diagnostics::RenderStage::MESH_RENDER);
            bool meshSuccess = RenderMeshes(/* ... */);
            if (meshSuccess) {
                tracker.EndStage(xraphics::diagnostics::RenderStage::MESH_RENDER);
            } else {
                tracker.EndStageWithError(xraphics::diagnostics::RenderStage::MESH_RENDER,
                                         xraphics::diagnostics::XR_MESH_RENDER_FAILED,
                                         "Mesh path rendering failed");
            }
        } else {
            tracker.SkipStage(xraphics::diagnostics::RenderStage::MESH_RENDER,
                            "Mesh path disabled");
        }
        
        // Present
        tracker.BeginStage(xraphics::diagnostics::RenderStage::PRESENT);
        bool presentSuccess = Present(/* ... */);
        if (presentSuccess) {
            tracker.EndStage(xraphics::diagnostics::RenderStage::PRESENT);
        } else {
            tracker.EndStageWithError(xraphics::diagnostics::RenderStage::PRESENT,
                                     xraphics::diagnostics::XR_PRESENT_FAILED,
                                     "Present failed");
        }
        
        // 结束帧
        tracker.BeginStage(xraphics::diagnostics::RenderStage::END_FRAME);
        // ... 现有的 EndFrame 代码 ...
        tracker.EndStage(xraphics::diagnostics::RenderStage::END_FRAME);
        
        tracker.EndFrame();
        
        // 清理旧帧
        g_frameTracker.CleanupOldFrames(10);
    }
}
```

## 高级用法

### 1. 使用 RAII  ScopedRenderStage

```cpp
void RenderMeshesInternal() {
    auto& tracker = frameTracker_.GetCurrentTracker();
    
    {
        ScopedRenderStage stage(tracker, xraphics::diagnostics::RenderStage::MESH_RENDER);
        
        // ... 渲染代码 ...
        
        if (success) {
            stage.Success();
        } else {
            stage.Fail(xraphics::diagnostics::XR_MESH_RENDER_FAILED, "Rendering failed");
        }
    } // 自动结束阶段
}
```

### 2. 条件阶段

```cpp
void RenderFrame() {
    auto& tracker = frameTracker_.GetCurrentTracker();
    
    // 条件 SDF 渲染
    if (config_.enableSDF) {
        tracker.BeginStage(xraphics::diagnostics::RenderStage::SDF_RENDER);
        // ... SDF 渲染代码 ...
        tracker.EndStage(xraphics::diagnostics::RenderStage::SDF_RENDER);
    } else {
        tracker.SkipStage(xraphics::diagnostics::RenderStage::SDF_RENDER,
                        "SDF rendering disabled in config");
    }
    
    // 条件抗锯齿
    if (config_.enableAA) {
        tracker.BeginStage(xraphics::diagnostics::RenderStage::ANTI_ALIASING);
        // ... AA 代码 ...
        tracker.EndStage(xraphics::diagnostics::RenderStage::ANTI_ALIASING);
    } else {
        tracker.SkipStage(xraphics::diagnostics::RenderStage::ANTI_ALIASING,
                        "Anti-aliasing disabled");
    }
}
```

### 3. 性能监控

```cpp
void LogPerformanceSummary() {
    auto& tracker = frameTracker_.GetCurrentTracker();
    
    // 获取阶段计时
    double sdfTime = tracker.GetStageTimeMs(xraphics::diagnostics::RenderStage::SDF_RENDER);
    double meshTime = tracker.GetStageTimeMs(xraphics::diagnostics::RenderStage::MESH_RENDER);
    double presentTime = tracker.GetStageTimeMs(xraphics::diagnostics::RenderStage::PRESENT);
    double totalTime = tracker.GetFrameTimeMs();
    
    // 记录性能指标
    DiagnosticIntegration::LogPerformanceMetrics(
        "OpenGL",
        CalculateFPS(),
        totalTime,
        cpuTimeMs,
        gpuTimeMs
    );
    
    // 记录阶段计时
    printf("Stage timings:\n%s", tracker.GetStageTimingsString().c_str());
}
```

### 4. 错误恢复

```cpp
void RenderWithRecovery() {
    auto& tracker = frameTracker_.GetCurrentTracker();
    
    // 尝试 SDF 渲染
    tracker.BeginStage(xraphics::diagnostics::RenderStage::SDF_RENDER);
    bool sdfSuccess = RenderSDF(/* ... */);
    
    if (!sdfSuccess) {
        tracker.EndStageWithError(xraphics::diagnostics::RenderStage::SDF_RENDER,
                                 xraphics::diagnostics::XR_SDF_RENDER_FAILED,
                                 "SDF rendering failed, attempting fallback");
        
        // 尝试回退到 CPU 渲染
        tracker.BeginStage(xraphics::diagnostics::RenderStage::MESH_RENDER);
        bool fallbackSuccess = RenderCPUFallback(/* ... */);
        
        if (fallbackSuccess) {
            tracker.EndStage(xraphics::diagnostics::RenderStage::MESH_RENDER);
            XR_DIAG_WARNING("SDF rendering failed, using CPU fallback");
        } else {
            tracker.EndStageWithError(xraphics::diagnostics::RenderStage::MESH_RENDER,
                                     xraphics::diagnostics::XR_MESH_RENDER_FAILED,
                                     "Both SDF and CPU fallback failed");
        }
    } else {
        tracker.EndStage(xraphics::diagnostics::RenderStage::SDF_RENDER);
    }
}
```

## 最佳实践

### 1. 阶段粒度

- **不要太细**：不要在每个函数调用都创建阶段
- **不要太粗**：不要将整个 Render() 函数作为一个阶段
- **建议粒度**：每个主要渲染操作一个阶段（SDF、Mesh、Present 等）

### 2. 错误处理

- 始终记录错误信息
- 使用适当的错误码
- 提供有用的上下文信息
- 考虑错误恢复策略

### 3. 性能考虑

- 在生产环境使用 `normal` 或 `error` 模式
- 使用 `debug` 模式仅用于调试
- 定期清理旧帧跟踪器
- 避免在每帧记录大量日志

### 4. 线程安全

- RenderStageTracker 不是线程安全的
- 确保在单线程中访问
- 如果需要多线程，使用互斥锁保护

## 调试技巧

### 1. 启用详细日志

```bash
export XFAWA_XRAPHICS_LOG=debug
./xraphics_app
```

### 2. 查看阶段计时

```cpp
auto& tracker = frameTracker_.GetCurrentTracker();
printf("Stage timings:\n%s", tracker.GetStageTimingsString().c_str());
```

### 3. 检查阶段状态

```cpp
if (tracker.IsStageFailed(xraphics::diagnostics::RenderStage::MESH_RENDER)) {
    printf("Mesh render failed!\n");
}

if (tracker.IsStageComplete(xraphics::diagnostics::RenderStage::SDF_RENDER)) {
    printf("SDF render completed successfully\n");
}
```

### 4. 生成诊断报告

```cpp
std::string report = Diagnostics::GetInstance().GenerateReport();
Diagnostics::GetInstance().SaveReport("diagnostic_report.txt");
```

## 故障排除

### 问题：阶段计时不准确

**解决方案**：
- 确保在阶段开始和结束之间没有阻塞操作
- 检查系统时钟分辨率
- 考虑使用高精度计时器

### 问题：内存使用增加

**解决方案**：
- 定期调用 `CleanupOldFrames()`
- 减少保留的帧数
- 检查是否有内存泄漏

### 问题：性能下降

**解决方案**：
- 降低日志级别
- 减少阶段数量
- 使用计数器而非日志

## 示例代码

完整的示例代码请查看：
- `RenderStageExample.cpp` - 基本使用示例
- `DiagnosticIntegrationExample.cpp` - 集成示例

## 下一步

- 阅读 `Phase3_Summary.md` 了解完成情况
- 查看 `RenderStageTracker.h` 了解完整 API
- 参考实际代码中的集成示例

## 支持

如有问题，请提交 Issue 到项目仓库。