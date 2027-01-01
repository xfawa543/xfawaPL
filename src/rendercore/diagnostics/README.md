# Xraphics Diagnostic System (XDS)

统一诊断系统为 xraphics 渲染系统提供日志、诊断、错误记录和崩溃报告功能。

## 概述

XDS 是一个平台无关的诊断系统，设计用于：
- 记录运行时诊断信息
- 跟踪性能统计
- 捕获错误和警告
- 生成诊断报告
- 支持崩溃报告（未来扩展）

## 架构

```
diagnostics/
├── Diagnostics.h/cpp           # 主接口和实现
├── DiagnosticConfig.h          # 配置管理
├── DiagnosticEvent.h           # 事件定义
├── DiagnosticErrorCodes.h      # 错误码定义
├── DiagnosticRingBuffer.h      # 环形缓冲区
├── DiagnosticCounters.h        # 计数器
├── DiagnosticPlatform.h        # 平台抽象接口
├── DiagnosticReport.h/cpp      # 报告生成
└── platform/
    ├── DiagnosticPlatformWindows.cpp  # Windows 实现
    └── DiagnosticPlatformLinux.cpp    # Linux 实现（stub）
```

## 使用方法

### 1. 初始化

```cpp
#include "diagnostics/Diagnostics.h"

using namespace xraphics::diagnostics;

// 初始化诊断系统
Diagnostics& diag = Diagnostics::GetInstance();
if (!diag.Initialize()) {
    // 处理初始化失败
}
```

### 2. 基本日志记录

```cpp
// 系统信息
diag.LogSystemInfo("System initialized");
diag.LogEngineInfo("Xraphics version: 1.3pre");
diag.LogPlatformInfo("Platform: Windows");

// 后端信息
diag.LogBackendInfo("OpenGL", "Backend initialized");
diag.LogBackendError("OpenGL", XR_BACKEND_INIT_FAILED, "Failed to create context");

// 设备信息
diag.LogDeviceInfo("GPU: NVIDIA GeForce RTX 3080");

// 资源生命周期
diag.LogResourceCreate("Texture", "texture_001");
diag.LogResourceUpload("Texture", "texture_001");
diag.LogResourceError("Texture", XR_RESOURCE_UPLOAD_FAILED, "Upload failed");

// 警告和错误
diag.LogWarning("Deprecated feature used");
diag.LogError(XR_INTERNAL_ERROR, "Something went wrong");
```

### 3. 使用宏（推荐）

```cpp
// 系统信息
XR_DIAG_SYSTEM("System initialized");

// 后端信息
XR_DIAG_BACKEND("OpenGL", "Backend initialized");
XR_DIAG_BACKEND_ERROR("OpenGL", XR_BACKEND_INIT_FAILED, "Failed");

// 设备信息
XR_DIAG_DEVICE("GPU information");

// 资源操作
XR_DIAG_RESOURCE_CREATE("Texture", "texture_001");
XR_DIAG_RESOURCE_ERROR("Texture", XR_RESOURCE_UPLOAD_FAILED, "Failed");

// 渲染阶段
XR_DIAG_STAGE_BEGIN(frameNumber, RenderStage::MESH_RENDER);
XR_DIAG_STAGE_END(frameNumber, RenderStage::MESH_RENDER);
XR_DIAG_STAGE_ERROR(frameNumber, RenderStage::MESH_RENDER, XR_MESH_RENDER_FAILED, "Failed");

// 警告和错误
XR_DIAG_WARNING("Warning message");
XR_DIAG_ERROR(XR_INTERNAL_ERROR, "Error message");
XR_DIAG_FATAL(XR_INTERNAL_ERROR, "Fatal error");
```

### 4. 计数器

```cpp
// 获取计数器实例
DiagnosticCounters& counters = diag.GetCounters();

// 增加计数器
counters.Increment(CounterType::PAINT_COUNT);
counters.Increment(CounterType::MESH_FRAME_COUNT);
counters.Increment(CounterType::RENDER_MESHES_OK);

// 获取计数器值
int64_t paintCount = counters.Get(CounterType::PAINT_COUNT);

// 使用宏
XR_DIAG_INC(CounterType::PAINT_COUNT);
XR_DIAG_GET(CounterType::PAINT_COUNT);
```

### 5. 环形缓冲区

```cpp
// 获取最近的事件
std::vector<DiagnosticEvent> events;
size_t count = diag.GetRecentEvents(events, 50);

// 获取错误事件
std::vector<DiagnosticEvent> errors;
size_t errorCount = diag.GetRecentErrors(errors, 100);

// 格式化事件
std::string formatted = diag.FormatEvent(events[0]);
```

### 6. 报告生成

```cpp
// 生成报告
std::string report = diag.GenerateReport();

// 保存报告到文件
diag.SaveReport("diagnostic_report.txt");

// 错误或崩溃时自动生成报告
diag.GenerateErrorReport();
diag.GenerateCrashReport();
```

## 配置

诊断系统通过环境变量配置：

### XFAWA_XRAPHICS_LOG

控制日志级别：
- `off` - 关闭诊断（仅保留严重错误）
- `error` - 仅记录错误
- `normal` - 标准模式（默认）
- `debug` - 详细调试信息
- `trace` - 极详细（性能影响大）

示例：
```bash
export XFAWA_XRAPHICS_LOG=debug
```

### XFAWA_XRAPHICS_LOG_DIR

日志文件目录：
```bash
export XFAWA_XRAPHICS_LOG_DIR=/var/log/xraphics
```

### XFAWA_XRAPHICS_REPORT

启用报告生成：
```bash
export XFAWA_XRAPHICS_REPORT=1
```

### XFAWA_XRAPHICS_VERIFY

启用验证模式（预留）：
```bash
export XFAWA_XRAPHICS_VERIFY=1
```

## 日志格式

### 控制台输出

```
[1234ms] [INFO][SYSTEM] System initialized
[1235ms] [ERROR][BACKEND] Failed to create context [error: 1004]
```

### 文件输出

```
[1234ms] [INFO][SYSTEM] System initialized
[1235ms] [ERROR][BACKEND] [OpenGL] Failed to create context [error: 1004]
```

### 报告格式

```
========================================
Xraphics Diagnostic Report
========================================

[ENGINE]
Xraphics Version: 1.3pre
Build Mode: Release

[SYSTEM]
Operating System: Windows
OS Version: 10.0 (Build 19045)
Architecture: x86_64
CPU: Intel Core i7-10700K
Logical Processors: 16
Process Bitness: 64
Memory: 8192 MB available / 32768 MB total

[COUNTERS]
paint=1000 meshFrame=999 renderMeshesOk=998 present=997 swapOk=997 swapFail=0

[ERROR SUMMARY]
errors=5 warnings=10 fatals=0

[RECENT ERRORS]
[1235ms] [ERROR][BACKEND] Failed to create context [error: 1004]

[RECENT EVENTS]
...
```

## 错误码

错误码定义在 `DiagnosticErrorCodes.h` 中：

- `XR_SUCCESS` (0) - 成功
- `XR_SYSTEM_INFO_FAILED` (1001) - 系统信息获取失败
- `XR_PLATFORM_INIT_FAILED` (1002) - 平台初始化失败
- `XR_BACKEND_INIT_FAILED` (2002) - 后端初始化失败
- `XR_RESOURCE_UPLOAD_FAILED` (4002) - 资源上传失败
- `XR_SHADER_COMPILE_FAILED` (5001) - Shader 编译失败
- `XR_MESH_RENDER_FAILED` (7002) - Mesh 渲染失败
- `XR_PRESENT_FAILED` (8001) - Present 失败

完整列表请查看 `DiagnosticErrorCodes.h`。

## 性能考虑

诊断系统设计上尽量低开销：

1. **日志级别过滤** - 低于当前级别的日志不会被处理
2. **环形缓冲区** - 固定容量，避免无限内存分配
3. **计数器** - 使用原子操作，线程安全
4. **条件编译** - 可以在编译时完全禁用

### 性能影响

- `off` 模式：几乎无开销
- `error` 模式：极低开销
- `normal` 模式：低开销
- `debug` 模式：中等开销
- `trace` 模式：高开销（仅用于调试）

## 线程安全

诊断系统是线程安全的：
- 环形缓冲区使用互斥锁保护
- 计数器使用原子操作
- 日志写入是线程安全的

## 平台支持

### Windows
- ✅ 完整支持
- ✅ 系统信息获取
- ✅ 崩溃处理（基础）

### Linux
- ⚠️ Stub 实现（未来扩展）
- 需要实现信号处理
- 需要实现 /proc 文件系统读取

## 最佳实践

1. **使用宏** - 宏提供更简洁的语法
2. **适当的日志级别** - 不要在每帧记录大量日志
3. **使用计数器** - 对于频繁操作使用计数器而非日志
4. **合理配置** - 生产环境使用 `normal` 或 `error` 模式
5. **定期清理** - 定期归档和清理旧日志文件

## 示例代码

查看 `TestDiagnostics.cpp` 获取完整的使用示例。

## 未来扩展

- [ ] Linux 平台完整支持
- [ ] 崩溃报告增强（MiniDump）
- [ ] CPU/GPU 渲染一致性验证
- [ ] 远程日志收集（可选）
- [ ] 日志轮转和压缩

## 许可证

与 xraphics 项目相同。

## 支持

如有问题，请提交 Issue 到项目仓库。