# Xraphics 诊断系统 - 快速参考卡

## 初始化

```cpp
#include "diagnostics/Diagnostics.h"
using namespace xraphics::diagnostics;

// 初始化
Diagnostics::GetInstance().Initialize();

// 关闭
Diagnostics::GetInstance().Shutdown();
```

## 日志记录

### 基本日志

```cpp
Diagnostics& diag = Diagnostics::GetInstance();

diag.Log(LogLevel::INFO, LogCategory::SYSTEM, "Message");
diag.LogWithError(LogLevel::ERROR, LogCategory::BACKEND, XR_ERROR_CODE, "Error");
diag.LogWithFrame(LogLevel::DEBUG, LogCategory::RENDER, frameNumber, "Frame message");
```

### 便捷方法

```cpp
diag.LogSystemInfo("System message");
diag.LogEngineInfo("Engine message");
diag.LogPlatformInfo("Platform message");
diag.LogBackendInfo("OpenGL", "Backend message");
diag.LogDeviceInfo("Device message");
diag.LogWarning("Warning message");
diag.LogError(XR_ERROR_CODE, "Error message");
diag.LogFatal(XR_ERROR_CODE, "Fatal message");
```

### 宏（推荐）

```cpp
XR_DIAG_SYSTEM("System message");
XR_DIAG_BACKEND("OpenGL", "Backend message");
XR_DIAG_BACKEND_ERROR("OpenGL", XR_ERROR_CODE, "Error");
XR_DIAG_DEVICE("Device message");
XR_DIAG_RESOURCE_CREATE("Texture", "texture_001");
XR_DIAG_RESOURCE_ERROR("Texture", XR_ERROR_CODE, "Error");
XR_DIAG_SHADER_ERROR("vertex", XR_ERROR_CODE, "Error");
XR_DIAG_STAGE_BEGIN(frame, RenderStage::MESH_RENDER);
XR_DIAG_STAGE_END(frame, RenderStage::MESH_RENDER);
XR_DIAG_STAGE_ERROR(frame, RenderStage::MESH_RENDER, XR_ERROR_CODE, "Error");
XR_DIAG_WARNING("Warning");
XR_DIAG_ERROR(XR_ERROR_CODE, "Error");
XR_DIAG_FATAL(XR_ERROR_CODE, "Fatal");
```

## 计数器

```cpp
DiagnosticCounters& counters = DiagnosticCountersGlobal::GetInstance();

// 增加/减少
counters.Increment(CounterType::PAINT_COUNT);
counters.Decrement(CounterType::PAINT_COUNT);
counters.Add(CounterType::PAINT_COUNT, 10);

// 获取
int64_t count = counters.Get(CounterType::PAINT_COUNT);

// 宏
XR_DIAG_INC(CounterType::PAINT_COUNT);
XR_DIAG_GET(CounterType::PAINT_COUNT);

// 格式化输出
printf("%s\n", counters.ToFormattedString().c_str());
```

## 渲染阶段跟踪

### 基本使用

```cpp
FrameTracker frameTracker;
RenderStageTracker& tracker = frameTracker.BeginFrame();

tracker.BeginStage(RenderStage::BEGIN_FRAME);
// ... 代码 ...
tracker.EndStage(RenderStage::BEGIN_FRAME);

tracker.BeginStage(RenderStage::MESH_RENDER);
// ... 代码 ...
bool success = true;
if (success) {
    tracker.EndStage(RenderStage::MESH_RENDER);
} else {
    tracker.EndStageWithError(RenderStage::MESH_RENDER, 
                             XR_MESH_RENDER_FAILED, "Error message");
}

tracker.EndFrame();
frameTracker.CleanupOldFrames(10);
```

### RAII 方式

```cpp
{
    ScopedRenderStage stage(tracker, RenderStage::MESH_RENDER);
    // ... 代码 ...
    stage.Success();
    // 或 stage.Fail(errorCode, message);
    // 或 stage.Skip(reason);
} // 自动结束
```

### 查询

```cpp
uint64_t frameNum = tracker.GetFrameNumber();
double frameTime = tracker.GetFrameTimeMs();
double stageTime = tracker.GetStageTimeMs(RenderStage::MESH_RENDER);
bool complete = tracker.IsStageComplete(RenderStage::MESH_RENDER);
bool failed = tracker.IsStageFailed(RenderStage::MESH_RENDER);
printf("%s", tracker.GetStageTimingsString().c_str());
```

## 集成层

```cpp
#include "diagnostics/DiagnosticIntegration.h"

// 后端初始化
DiagnosticIntegration::LogBackendInit("OpenGL", success, errorMessage);

// OpenGL 设备信息
DiagnosticIntegration::LogOpenGLDevice(vendor, renderer, version, glslVersion);

// Shader 编译
DiagnosticIntegration::LogShaderCompilation("vertex", "shader_id", success, errorMessage);

// 资源操作
DiagnosticIntegration::LogResourceOperation("Create", "Texture", "texture_001", success, errorMessage);

// 渲染阶段（带计时）
DiagnosticIntegration::LogRenderStageWithTiming(frame, RenderStage::MESH_RENDER, 
                                                success, elapsedMs, errorMessage);

// 性能指标
DiagnosticIntegration::LogPerformanceMetrics("OpenGL", fps, frameTimeMs, cpuTimeMs, gpuTimeMs);

// 系统信息
DiagnosticIntegration::LogSystemInfoFromLegacy(osInfo, cpuInfo, processorCount, memoryInfo);
```

## 环形缓冲区

```cpp
Diagnostics& diag = Diagnostics::GetInstance();

// 获取最近事件
std::vector<DiagnosticEvent> events;
size_t count = diag.GetRecentEvents(events, 50);

// 获取错误事件
std::vector<DiagnosticEvent> errors;
size_t errorCount = diag.GetRecentErrors(errors, 100);

// 按分类获取
std::vector<DiagnosticEvent> backendEvents;
size_t backendCount = diag.GetEventsByCategory(backendEvents, LogCategory::BACKEND, 50);

// 格式化
std::string formatted = diag.FormatEvent(events[0]);
std::string allFormatted = diag.FormatEvents(events);
```

## 报告生成

```cpp
Diagnostics& diag = Diagnostics::GetInstance();

// 生成报告
std::string report = diag.GenerateReport();

// 保存报告
diag.SaveReport("report.txt");

// 错误报告
diag.GenerateErrorReport();

// 崩溃报告
diag.GenerateCrashReport();
```

## 配置

### 环境变量

```bash
# 日志级别
export XFAWA_XRAPHICS_LOG=normal  # off/error/normal/debug/trace

# 日志目录
export XFAWA_XRAPHICS_LOG_DIR=/var/log/xraphics

# 启用报告
export XFAWA_XRAPHICS_REPORT=1

# 启用验证（预留）
export XFAWA_XRAPHICS_VERIFY=1
```

### 运行时配置

```cpp
DiagnosticConfig& config = diag.GetConfig();
config.mode = DiagnosticMode::DEBUG;
config.minLevel = LogLevel::DEBUG;
config.enableConsole = true;
config.enableFile = true;
config.ringBufferCapacity = 1024;
```

## 错误码

### 常用错误码

```cpp
XR_SUCCESS                      // 0 - 成功
XR_SYSTEM_INFO_FAILED           // 1001
XR_PLATFORM_INIT_FAILED         // 1002
XR_BACKEND_INIT_FAILED          // 2002
XR_RESOURCE_CREATE_FAILED       // 4001
XR_RESOURCE_UPLOAD_FAILED       // 4002
XR_SHADER_COMPILE_FAILED        // 5001
XR_SHADER_LINK_FAILED           // 5002
XR_SDF_RENDER_FAILED            // 7001
XR_MESH_RENDER_FAILED           // 7002
XR_PRESENT_FAILED               // 8001
XR_INTERNAL_ERROR               // 10001
```

### 获取错误消息

```cpp
const char* msg = GetErrorMessage(XR_MESH_RENDER_FAILED);
printf("Error: %s\n", msg);
```

## 日志级别

```cpp
LogLevel::TRACE    // 极详细
LogLevel::DEBUG    // 调试
LogLevel::INFO     // 信息
LogLevel::WARNING  // 警告
LogLevel::ERROR    // 错误
LogLevel::FATAL    // 致命
```

## 日志分类

```cpp
LogCategory::SYSTEM       // 系统
LogCategory::ENGINE       // 引擎
LogCategory::PLATFORM     // 平台
LogCategory::BACKEND      // 后端
LogCategory::DEVICE       // 设备
LogCategory::RESOURCE     // 资源
LogCategory::SHADER       // Shader
LogCategory::SCENE        // 场景
LogCategory::SDF          // SDF
LogCategory::MESH         // Mesh
LogCategory::MATERIAL     // 材质
LogCategory::LIGHTING     // 光照
LogCategory::RENDER       // 渲染
LogCategory::PRESENT      // 呈现
LogCategory::PERFORMANCE  // 性能
LogCategory::VALIDATION   // 验证
LogCategory::WARNING      // 警告
LogCategory::ERROR        // 错误
LogCategory::CRASH        // 崩溃
```

## 渲染阶段

```cpp
RenderStage::BEGIN_FRAME
RenderStage::SCENE_UPDATE
RenderStage::RESOURCE_UPDATE
RenderStage::SDF_RENDER
RenderStage::MESH_RENDER
RenderStage::LIGHTING
RenderStage::POST_PROCESS
RenderStage::ANTI_ALIASING
RenderStage::PRESENT
RenderStage::END_FRAME
```

## 计数器类型

```cpp
// 现有计数器
CounterType::PAINT_COUNT
CounterType::MESH_FRAME_COUNT
CounterType::ACTIVE_TRUE_COUNT
CounterType::ACTIVE_FALSE_COUNT
CounterType::RENDER_MESHES_COUNT
CounterType::RENDER_MESHES_OK
CounterType::PRESENT_COUNT
CounterType::SWAP_OK
CounterType::SWAP_FAIL

// 新增计数器
CounterType::BACKEND_INIT_SUCCESS
CounterType::BACKEND_INIT_FAIL
CounterType::RESOURCE_CREATE_SUCCESS
CounterType::RESOURCE_CREATE_FAIL
CounterType::SHADER_COMPILE_SUCCESS
CounterType::SHADER_COMPILE_FAIL
CounterType::SDF_RENDER_SUCCESS
CounterType::SDF_RENDER_FAIL
CounterType::MESH_RENDER_SUCCESS
CounterType::MESH_RENDER_FAIL
// ... 更多
```

## 调试技巧

### 启用详细日志

```bash
export XFAWA_XRAPHICS_LOG=debug
./xraphics_app
```

### 查看日志文件

```bash
export XFAWA_XRAPHICS_LOG_DIR=/tmp/logs
./xraphics_app
cat /tmp/logs/xraphics_*.log
```

### 生成报告

```bash
export XFAWA_XRAPHICS_REPORT=1
./xraphics_app
# 报告自动生成
```

### 分析计数器

```cpp
auto& counters = DiagnosticCountersGlobal::GetInstance();
printf("Counters: %s\n", counters.ToFormattedString().c_str());
printf("Errors: %s\n", counters.GetErrorSummary().c_str());
```

## 性能考虑

- **生产环境**：使用 `error` 或 `normal` 模式
- **开发环境**：使用 `debug` 模式
- **深度调试**：使用 `trace` 模式（注意性能）
- **频繁操作**：使用计数器而非日志
- **定期清理**：调用 `CleanupOldFrames()`

## 最佳实践

1. ✅ 使用宏简化代码
2. ✅ 适当的日志级别
3. ✅ 计数器记录频繁操作
4. ✅ 定期清理旧帧
5. ✅ 提供有用的错误信息
6. ✅ 使用适当的错误码
7. ✅ 避免记录敏感信息
8. ✅ 监控性能影响

## 常见问题

### Q: 如何禁用诊断系统？

```bash
export XFAWA_XRAPHICS_LOG=off
```

### Q: 如何查看最近的错误？

```cpp
std::vector<DiagnosticEvent> errors;
diag.GetRecentErrors(errors, 100);
for (const auto& err : errors) {
    printf("%s\n", diag.FormatEvent(err).c_str());
}
```

### Q: 如何获取特定分类的事件？

```cpp
std::vector<DiagnosticEvent> events;
diag.GetEventsByCategory(events, LogCategory::BACKEND, 50);
```

### Q: 如何记录性能指标？

```cpp
DiagnosticIntegration::LogPerformanceMetrics(
    "OpenGL", fps, frameTimeMs, cpuTimeMs, gpuTimeMs
);
```

### Q: 如何跟踪渲染阶段？

```cpp
RenderStageTracker& tracker = frameTracker.BeginFrame();
tracker.BeginStage(RenderStage::MESH_RENDER);
// ... 代码 ...
tracker.EndStage(RenderStage::MESH_RENDER);
```

## 文件位置

- **头文件**: `src/rendercore/diagnostics/`
- **实现**: `src/rendercore/diagnostics/`
- **文档**: `src/rendercore/diagnostics/*.md`
- **示例**: `src/rendercore/diagnostics/*Example.cpp`

## 更多信息

- `README.md` - 完整文档
- `INTEGRATION_GUIDE.md` - 集成指南
- `COMPLETE_SYSTEM_SUMMARY.md` - 系统总结
- `Phase3_INTEGRATION_GUIDE.md` - Phase 3 集成指南

---

**快速参考卡 - 版本 1.0**