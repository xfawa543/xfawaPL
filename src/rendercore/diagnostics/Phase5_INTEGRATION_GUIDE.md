# Phase 5 集成指南：崩溃保护

本文档说明如何将崩溃保护系统集成到现有的 xraphics 代码中。

## 概述

Phase 5 提供了完整的崩溃保护系统，包括崩溃处理器、异常处理、信号处理、崩溃报告生成和日志保留功能。本指南展示如何在实际的 xraphics 代码中集成这些功能。

## 核心组件

### 1. CrashHandler

主要的崩溃处理器，提供：
- 崩溃处理器初始化和安装
- 崩溃回调注册
- 崩溃报告生成
- 日志保留

### 2. CrashProtection

便捷的命名空间函数：
- `Initialize()` - 初始化
- `Install()` - 安装处理器
- `Uninstall()` - 卸载处理器
- `OnCrash()` - 注册回调
- `GenerateReport()` - 生成报告

### 3. ScopedCrashHandler

RAII 辅助类，自动管理崩溃处理器。

## 集成步骤

### 步骤 1：包含头文件

在需要崩溃保护的文件中：

```cpp
#include "diagnostics/CrashHandler.h"
#include "diagnostics/Diagnostics.h"

using namespace xraphics::diagnostics;
```

### 步骤 2：在应用程序启动时初始化

#### 2.1 在 main() 函数中初始化

```cpp
int main() {
    // 初始化诊断系统
    if (!Diagnostics::GetInstance().Initialize()) {
        fprintf(stderr, "Failed to initialize diagnostic system\n");
        return 1;
    }
    
    // 初始化崩溃保护
    CrashHandlerConfig config;
    config.generateCrashReport = true;
    config.preserveRecentLogs = true;
    config.captureStackTrace = true;
    
    if (!CrashProtection::Initialize(config)) {
        fprintf(stderr, "Failed to initialize crash protection\n");
        return 1;
    }
    
    // 安装崩溃处理器
    if (!CrashProtection::Install()) {
        fprintf(stderr, "Failed to install crash handlers\n");
        return 1;
    }
    
    // 注册崩溃回调
    CrashProtection::OnCrash([](const CrashDetails& details) {
        fprintf(stderr, "\n!!! CRASH DETECTED !!!\n");
        fprintf(stderr, "Type: %s\n", CrashTypeToString(details.crashType));
        fprintf(stderr, "Description: %s\n", details.crashDescription.c_str());
        fprintf(stderr, "Crash report has been saved.\n");
    });
    
    // ... 应用程序代码 ...
    
    // 清理
    CrashProtection::Uninstall();
    Diagnostics::GetInstance().Shutdown();
    
    return 0;
}
```

#### 2.2 在应用程序类中初始化

```cpp
class XraphicsApplication {
private:
    bool crashProtectionEnabled_ = false;
    
public:
    bool Initialize() {
        // 初始化诊断系统
        if (!Diagnostics::GetInstance().Initialize()) {
            return false;
        }
        
        // 初始化崩溃保护
        CrashHandlerConfig config;
        config.generateCrashReport = true;
        config.preserveRecentLogs = true;
        
        if (!CrashProtection::Initialize(config)) {
            return false;
        }
        
        if (!CrashProtection::Install()) {
            return false;
        }
        
        crashProtectionEnabled_ = true;
        
        // 注册崩溃回调
        CrashProtection::OnCrash([this](const CrashDetails& details) {
            OnCrashDetected(details);
        });
        
        return true;
    }
    
    void Shutdown() {
        if (crashProtectionEnabled_) {
            CrashProtection::Uninstall();
            crashProtectionEnabled_ = false;
        }
        
        Diagnostics::GetInstance().Shutdown();
    }
    
private:
    void OnCrashDetected(const CrashDetails& details) {
        // 处理崩溃
        fprintf(stderr, "Crash detected in application\n");
        
        // 保存关键数据
        SaveCriticalData();
        
        // 通知用户
        NotifyUserOfCrash(details);
    }
};
```

### 步骤 3：集成到渲染循环

#### 3.1 在渲染循环中保护

```cpp
void RenderLoop() {
    // 确保崩溃保护已启用
    if (!CrashProtection::IsActive()) {
        CrashHandlerConfig config;
        config.generateCrashReport = true;
        CrashProtection::Initialize(config);
        CrashProtection::Install();
    }
    
    while (running) {
        // 渲染代码会被崩溃保护自动保护
        RenderFrame();
        
        // 任何崩溃都会被捕获并生成报告
    }
}
```

#### 3.2 在 WM_PAINT 处理中保护

```cpp
LRESULT CALLBACK WndProc(HWND hWnd, UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
        case WM_PAINT: {
            // 崩溃保护会自动捕获任何崩溃
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hWnd, &ps);
            
            // ... 渲染代码 ...
            
            EndPaint(hWnd, &ps);
            return 0;
        }
    }
    return DefWindowProc(hWnd, message, wParam, lParam);
}
```

### 步骤 4：使用 RAII 自动管理

#### 4.1 在作用域中启用崩溃保护

```cpp
void CriticalOperation() {
    // 在这个作用域内启用崩溃保护
    ScopedCrashHandler scopedHandler;
    
    // ... 关键操作代码 ...
    
    // 崩溃保护会自动管理
} // 自动卸载崩溃处理器
```

#### 4.2 在类中使用 RAII

```cpp
class RenderContext {
private:
    ScopedCrashHandler crashHandler_;
    
public:
    RenderContext() {
        // 崩溃处理器自动安装
    }
    
    ~RenderContext() {
        // 崩溃处理器自动卸载
    }
    
    void Render() {
        // 渲染代码受崩溃保护
    }
};
```

### 步骤 5：注册崩溃回调

#### 5.1 基本回调

```cpp
CrashProtection::OnCrash([](const CrashDetails& details) {
    printf("Crash detected:\n");
    printf("  Type: %s\n", CrashTypeToString(details.crashType));
    printf("  Description: %s\n", details.crashDescription.c_str());
    printf("  Exception Code: 0x%X\n", details.exceptionCode);
    printf("  Fault Address: 0x%lx\n", details.faultAddress);
});
```

#### 5.2 保存关键数据

```cpp
CrashProtection::OnCrash([](const CrashDetails& details) {
    // 保存关键数据
    SaveDiagnosticData(details);
    
    // 通知用户
    ShowCrashDialog(details);
    
    // 生成报告
    CrashProtection::GenerateReport("crash_report.txt");
});
```

#### 5.3 多个回调

```cpp
// 回调 1：记录日志
CrashProtection::OnCrash([](const CrashDetails& details) {
    Diagnostics::GetInstance().LogFatal(details.exceptionCode, details.crashDescription);
});

// 回调 2：保存数据
CrashProtection::OnCrash([](const CrashDetails& details) {
    SaveCriticalData(details);
});

// 回调 3：通知用户
CrashProtection::OnCrash([](const CrashDetails& details) {
    NotifyUser(details);
});
```

### 步骤 6：配置崩溃处理器

#### 6.1 自定义配置

```cpp
CrashHandlerConfig config;

// 启用异常处理
config.enableExceptionHandling = true;
config.enableSignalHandling = true;
config.enableWindowsExceptionFilter = true;

// 启用崩溃报告
config.generateCrashReport = true;
config.reportDirectory = ".";

// 启用堆栈跟踪
config.captureStackTrace = true;
config.maxStackTraceFrames = 64;

// 启用日志保留
config.preserveRecentLogs = true;
config.preservedLogEvents = 100;

// 安全设置
config.asyncSignalSafe = true;

CrashProtection::Initialize(config);
CrashProtection::Install();
```

#### 6.2 最小配置

```cpp
CrashHandlerConfig config;
config.generateCrashReport = true;
config.preserveRecentLogs = false;
config.captureStackTrace = false;

CrashProtection::Initialize(config);
CrashProtection::Install();
```

### 步骤 7：日志保留

#### 7.1 启用日志保留

```cpp
CrashHandlerConfig config;
config.preserveRecentLogs = true;
config.preservedLogEvents = 100;

CrashHandler::GetInstance().Initialize(config);
CrashHandler::GetInstance().SetPreserveLogLevel(LogLevel::INFO);
CrashHandler::GetInstance().PreserveRecentLogs();
```

#### 7.2 获取保留的日志

```cpp
std::vector<DiagnosticEvent> preservedLogs = 
    CrashHandler::GetInstance().GetPreservedLogs();

for (const auto& event : preservedLogs) {
    printf("%s\n", Diagnostics::GetInstance().FormatEvent(event).c_str());
}
```

### 步骤 8：手动触发崩溃报告（测试）

```cpp
// 用于测试的手动崩溃报告
CrashHandler::GetInstance().TriggerCrashReport(
    CrashType::ACCESS_VIOLATION,
    0xC0000005,
    "Simulated access violation for testing"
);
```

## 高级用法

### 1. 条件崩溃保护

```cpp
void EnableCrashProtectionIfNeeded() {
    if (!CrashProtection::IsActive()) {
        CrashProtection::Initialize();
        CrashProtection::Install();
    }
}
```

### 2. 崩溃恢复

```cpp
CrashProtection::OnCrash([](const CrashDetails& details) {
    // 尝试恢复
    if (CanRecover(details)) {
        AttemptRecovery();
    }
});
```

### 3. 崩溃报告自定义

```cpp
CrashProtection::OnCrash([](const CrashDetails& details) {
    // 生成自定义报告
    std::string report = GenerateCustomCrashReport(details);
    
    // 保存到文件
    DiagnosticReportGenerator::SaveToFile(report, "custom_crash_report.txt");
});
```

## 最佳实践

### 1. 初始化时机

- **尽早初始化**：在应用程序启动时
- **渲染前确保启用**：在渲染循环前
- **关键操作前检查**：在执行关键操作前

### 2. 回调使用

- **注册多个回调**：分别处理不同的任务
- **避免复杂操作**：回调中不要执行复杂操作
- **异步安全**：在信号处理程序中只使用异步安全函数

### 3. 报告生成

- **自动生成**：启用 `generateCrashReport`
- **手动生成**：在关键错误时手动生成
- **定期生成**：定期生成诊断报告

### 4. 日志保留

- **保留关键日志**：设置适当的日志级别
- **限制数量**：避免内存无限增长
- **定期清理**：清理旧日志

## 调试技巧

### 1. 检查崩溃保护状态

```cpp
if (CrashProtection::IsActive()) {
    printf("Crash protection is active\n");
} else {
    printf("Crash protection is not active\n");
}
```

### 2. 获取崩溃详情

```cpp
if (CrashProtection::GetDetails().hasCrash) {
    CrashDetails details = CrashProtection::GetDetails();
    printf("Crash Type: %s\n", CrashTypeToString(details.crashType));
    printf("Description: %s\n", details.crashDescription.c_str());
}
```

### 3. 测试崩溃报告

```cpp
// 手动触发崩溃报告进行测试
CrashHandler::GetInstance().TriggerCrashReport(
    CrashType::EXCEPTION,
    0,
    "Test crash"
);
```

## 故障排除

### 问题：崩溃处理器未安装

**解决方案**：
1. 检查 `CrashProtection::Initialize()` 是否成功
2. 检查 `CrashProtection::Install()` 是否成功
3. 检查 `CrashProtection::IsActive()` 返回值

### 问题：崩溃回调未被调用

**解决方案**：
1. 检查回调是否已注册
2. 检查崩溃处理器是否已安装
3. 检查回调函数是否正确

### 问题：崩溃报告未生成

**解决方案**：
1. 检查 `generateCrashReport` 配置
2. 检查报告目录是否可写
3. 检查磁盘空间

## 示例代码

完整的示例代码请查看：
- `CrashHandlerExample.cpp` - 10 个完整示例
- `TestCompleteSystem.cpp` - 完整系统测试

## 下一步

- 阅读 `Phase5_Summary.md` 了解完成情况
- 查看 `CrashHandler.h` 了解完整 API
- 参考实际代码中的集成示例

## 支持

如有问题，请提交 Issue 到项目仓库。