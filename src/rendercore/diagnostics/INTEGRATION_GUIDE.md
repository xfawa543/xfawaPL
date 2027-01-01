# Xraphics 诊断系统集成指南

本文档说明如何将新的统一诊断系统集成到现有的 xraphics 代码中。

## 快速开始

### 1. 包含头文件

在任何需要使用诊断系统的文件中：

```cpp
#include "diagnostics/Diagnostics.h"
#include "diagnostics/DiagnosticIntegration.h"

using namespace xraphics::diagnostics;
```

### 2. 初始化诊断系统

在程序启动时初始化：

```cpp
int main() {
    // 初始化诊断系统
    if (!Diagnostics::GetInstance().Initialize()) {
        fprintf(stderr, "Failed to initialize diagnostic system\n");
        return 1;
    }
    
    // ... 其余代码 ...
    
    // 程序退出时关闭
    Diagnostics::GetInstance().Shutdown();
    return 0;
}
```

## 集成点

### 1. 后端初始化

在 `OpenGLBackend::Init()` 或 `CPUBackend::Init()` 中：

```cpp
bool OpenGLBackend::Init(XrWindowHandle window, const RenderConfig& config) {
    // 记录后端初始化开始
    DiagnosticIntegration::LogBackendInit("OpenGL", false);
    
    // ... 现有初始化代码 ...
    
    bool success = /* 初始化逻辑 */;
    
    // 记录初始化结果
    if (success) {
        DiagnosticIntegration::LogBackendInit("OpenGL", true);
    } else {
        DiagnosticIntegration::LogBackendInit("OpenGL", false, "Failed to create GL context");
    }
    
    return success;
}
```

### 2. OpenGL 设备信息

在获取 OpenGL 信息后：

```cpp
void LogOpenGLDeviceInfo() {
    const GLubyte* vendor = glGetString(GL_VENDOR);
    const GLubyte* renderer = glGetString(GL_RENDERER);
    const GLubyte* version = glGetString(GL_VERSION);
    const GLubyte* glslVersion = glGetString(GL_SHADING_LANGUAGE_VERSION);
    
    DiagnosticIntegration::LogOpenGLDevice(
        reinterpret_cast<const char*>(vendor),
        reinterpret_cast<const char*>(renderer),
        reinterpret_cast<const char*>(version),
        reinterpret_cast<const char*>(glslVersion)
    );
}
```

### 3. Shader 编译

在 shader 编译代码中：

```cpp
bool CompileShader(GLuint shader, const char* source, const std::string& type) {
    glShaderSource(shader, 1, &source, nullptr);
    glCompileShader(shader);
    
    GLint success;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &success);
    
    if (!success) {
        char infoLog[512];
        glGetShaderInfoLog(shader, 512, nullptr, infoLog);
        
        DiagnosticIntegration::LogShaderCompilation(type, "shader_id", false, infoLog);
        return false;
    }
    
    DiagnosticIntegration::LogShaderCompilation(type, "shader_id", true);
    return true;
}
```

### 4. 资源管理

在资源创建和上传时：

```cpp
bool CreateTexture(const TextureData& data) {
    GLuint texture;
    glGenTextures(1, &texture);
    
    if (texture == 0) {
        DiagnosticIntegration::LogResourceOperation(
            "Create", "Texture", "unknown", false, "glGenTextures failed"
        );
        return false;
    }
    
    std::string textureId = "texture_" + std::to_string(texture);
    DiagnosticIntegration::LogResourceOperation(
        "Create", "Texture", textureId, true
    );
    
    // 上传纹理数据
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexImage2D(/* ... */);
    
    GLenum error = glGetError();
    if (error != GL_NO_ERROR) {
        DiagnosticIntegration::LogResourceOperation(
            "Upload", "Texture", textureId, false, "glTexImage2D failed"
        );
        return false;
    }
    
    DiagnosticIntegration::LogResourceOperation(
        "Upload", "Texture", textureId, true
    );
    
    return true;
}
```

### 5. 渲染阶段

在渲染循环中：

```cpp
void RenderFrame(uint64_t frameNumber) {
    auto startTime = std::chrono::high_resolution_clock::now();
    
    // SDF 渲染
    auto stageStart = std::chrono::high_resolution_clock::now();
    bool sdfSuccess = RenderSDF(/* ... */);
    auto stageEnd = std::chrono::high_resolution_clock::now();
    double sdfMs = std::chrono::duration<double, std::milli>(stageEnd - stageStart).count();
    
    DiagnosticIntegration::LogRenderStageWithTiming(
        frameNumber, RenderStage::SDF_RENDER, sdfSuccess, sdfMs
    );
    
    // Mesh 渲染
    stageStart = std::chrono::high_resolution_clock::now();
    bool meshSuccess = RenderMeshes(/* ... */);
    stageEnd = std::chrono::high_resolution_clock::now();
    double meshMs = std::chrono::duration<double, std::milli>(stageEnd - stageStart).count();
    
    DiagnosticIntegration::LogRenderStageWithTiming(
        frameNumber, RenderStage::MESH_RENDER, meshSuccess, meshMs
    );
    
    // Present
    stageStart = std::chrono::high_resolution_clock::now();
    bool presentSuccess = Present(/* ... */);
    stageEnd = std::chrono::high_resolution_clock::now();
    double presentMs = std::chrono::duration<double, std::milli>(stageEnd - stageStart).count();
    
    DiagnosticIntegration::LogRenderStageWithTiming(
        frameNumber, RenderStage::PRESENT, presentSuccess, presentMs
    );
}
```

### 6. 性能监控

在性能统计代码中：

```cpp
void UpdatePerformanceMetrics() {
    // 计算 FPS
    static auto lastTime = std::chrono::high_resolution_clock::now();
    static int frameCount = 0;
    frameCount++;
    
    auto now = std::chrono::high_resolution_clock::now();
    auto elapsed = std::chrono::duration<double>(now - lastTime).count();
    
    if (elapsed >= 1.0) {
        double fps = frameCount / elapsed;
        double frameTimeMs = (elapsed * 1000.0) / frameCount;
        
        DiagnosticIntegration::LogPerformanceMetrics(
            "OpenGL",
            fps,
            frameTimeMs,
            cpuTimeMs,  // 从性能统计获取
            gpuTimeMs   // 从 GL timer query 获取
        );
        
        frameCount = 0;
        lastTime = now;
    }
}
```

### 7. 错误处理

在错误处理代码中：

```cpp
// 资源加载失败
if (!LoadResource(path)) {
    XR_DIAG_ERROR(XR_RESOURCE_CREATE_FAILED, 
                 "Failed to load resource: " + path);
    return false;
}

// Shader 编译失败
if (!CompileShader(shader, source, "fragment")) {
    XR_DIAG_ERROR(XR_SHADER_COMPILE_FAILED,
                 "Fragment shader compilation failed");
    return false;
}

// 后端初始化失败
if (!backend->Init(window, config)) {
    XR_DIAG_FATAL(XR_BACKEND_INIT_FAILED,
                 "Critical: Failed to initialize " + backendName);
    return false;
}
```

### 8. 计数器集成

在现有计数器更新的地方：

```cpp
// 旧代码
g_diag.paintCount++;

// 新代码（保持兼容）
DiagnosticCountersGlobal::GetInstance().Increment(CounterType::PAINT_COUNT);

// 或者使用宏
XR_DIAG_INC(CounterType::PAINT_COUNT);
```

### 9. 同步旧计数器

在程序启动时同步旧计数器的值：

```cpp
void SyncLegacyCounters() {
    // 从旧的诊断系统获取计数器值
    extern DiagLaunchState g_diag;
    
    DiagnosticIntegration::SyncCountersFromLegacy(
        g_diag.paintCount,
        g_diag.meshFrameCount,
        g_diag.activeTrueCount,
        g_diag.activeFalseCount,
        g_diag.renderMeshesCount,
        g_diag.renderMeshesOk,
        g_diag.presentCount,
        g_diag.swapOk,
        g_diag.swapFail
    );
}
```

## 完整集成示例

### OpenGLBackend.cpp 集成

```cpp
#include "diagnostics/Diagnostics.h"
#include "diagnostics/DiagnosticIntegration.h"

using namespace xraphics::diagnostics;

bool OpenGLBackend::Init(XrWindowHandle window, const RenderConfig& config) {
    // 1. 记录后端初始化开始
    DiagnosticIntegration::LogBackendInit("OpenGL", false);
    
    // 2. 创建 OpenGL 上下文
    HGLRC rc = wglCreateContext(hdc);
    if (!rc) {
        DiagnosticIntegration::LogBackendInit("OpenGL", false, 
            "wglCreateContext failed");
        return false;
    }
    
    // 3. 记录上下文创建
    LogContextCreation(true);
    
    // 4. 记录设备信息
    const GLubyte* vendor = glGetString(GL_VENDOR);
    const GLubyte* renderer = glGetString(GL_RENDERER);
    const GLubyte* version = glGetString(GL_VERSION);
    DiagnosticIntegration::LogOpenGLDevice(
        reinterpret_cast<const char*>(vendor),
        reinterpret_cast<const char*>(renderer),
        reinterpret_cast<const char*>(version),
        "4.60"
    );
    
    // 5. 记录成功
    DiagnosticIntegration::LogBackendInit("OpenGL", true);
    
    return true;
}

bool OpenGLBackend::RenderMeshes(const RenderView& view, 
                                const MeshRaster* meshes, 
                                uint32_t meshCount) {
    auto startTime = std::chrono::high_resolution_clock::now();
    
    // ... 渲染代码 ...
    
    bool success = /* 渲染逻辑 */;
    
    auto endTime = std::chrono::high_resolution_clock::now();
    double elapsedMs = std::chrono::duration<double, std::milli>(endTime - startTime).count();
    
    DiagnosticIntegration::LogRenderStageWithTiming(
        currentFrameNumber_,
        RenderStage::MESH_RENDER,
        success,
        elapsedMs,
        success ? "" : "Rendering failed"
    );
    
    return success;
}
```

## 最佳实践

### 1. 日志级别选择

- **TRACE**: 极详细的执行事件（仅调试时使用）
- **DEBUG**: 开发调试信息（资源创建、阶段开始/结束）
- **INFO**: 正常状态变化（后端初始化、设备信息）
- **WARNING**: 异常但可继续（废弃功能、性能警告）
- **ERROR**: 操作失败（资源加载失败、shader 编译失败）
- **FATAL**: 无法继续的严重错误（后端初始化失败）

### 2. 性能考虑

- 不要在每帧记录大量日志
- 使用计数器而非日志记录频繁操作
- 在生产环境使用 `normal` 或 `error` 模式
- 使用 `debug` 模式仅用于调试

### 3. 错误信息

- 提供有用的错误上下文
- 包含错误码
- 不要记录敏感信息（用户路径、密码等）
- 使用 `SanitizePath()` 清理路径

### 4. 计数器使用

- 使用计数器记录成功/失败次数
- 定期输出计数器摘要
- 不要为每个操作都记录日志

## 调试技巧

### 1. 启用详细日志

```bash
export XFAWA_XRAPHICS_LOG=debug
./xraphics_app
```

### 2. 查看日志文件

```bash
export XFAWA_XRAPHICS_LOG_DIR=/tmp/xraphics_logs
./xraphics_app
cat /tmp/xraphics_logs/xraphics_*.log
```

### 3. 生成诊断报告

```bash
export XFAWA_XRAPHICS_REPORT=1
./xraphics_app
# 报告会自动生成
```

### 4. 分析计数器

```cpp
// 在代码中定期输出计数器
auto& counters = DiagnosticCountersGlobal::GetInstance();
printf("Counters: %s\n", counters.ToFormattedString().c_str());
```

## 故障排除

### 问题：诊断系统未初始化

**解决方案**：确保在程序启动时调用 `Diagnostics::GetInstance().Initialize()`

### 问题：日志不输出

**解决方案**：
1. 检查环境变量 `XFAWA_XRAPHICS_LOG` 设置
2. 检查日志级别是否太低
3. 检查日志目录是否可写

### 问题：性能下降

**解决方案**：
1. 使用 `normal` 或 `error` 模式而非 `debug` 或 `trace`
2. 减少日志输出频率
3. 使用计数器而非日志

### 问题：报告生成失败

**解决方案**：
1. 检查报告目录是否可写
2. 检查磁盘空间
3. 检查文件权限

## 下一步

- 阅读 `README.md` 了解完整 API
- 查看 `TestDiagnostics.cpp` 了解测试示例
- 查看 `DiagnosticIntegrationExample.cpp` 了解集成示例
- 参考 `DiagnosticErrorCodes.h` 了解所有错误码

## 支持

如有问题，请提交 Issue 到项目仓库。