# Phase 4 集成指南：诊断报告系统

本文档说明如何将诊断报告系统集成到现有的 xraphics 代码中。

## 概述

Phase 4 提供了完整的诊断报告系统，包括报告生成器、报告快照、错误报告和崩溃报告。本指南展示如何在实际的 xraphics 代码中集成这些功能。

## 核心组件

### 1. DiagnosticReportGenerator

主要的报告生成器，提供：
- 基本报告生成
- 自定义报告生成
- 最小报告生成
- 错误报告生成
- 崩溃报告生成
- 报告保存

### 2. ReportOptions

报告配置选项：
- 报告格式
- 包含的部分
- 最大事件数量
- 路径脱敏
- 报告 ID

### 3. DiagnosticReportSnapshot

报告快照，捕获当前状态用于 Later 分析。

## 集成步骤

### 步骤 1：包含头文件

在需要报告功能的文件中：

```cpp
#include "diagnostics/DiagnosticReport.h"
#include "diagnostics/Diagnostics.h"

using namespace xraphics::diagnostics;
```

### 步骤 2：基本报告生成

#### 2.1 在错误处理中生成报告

```cpp
bool InitializeBackend() {
    if (!backend->Init(window, config)) {
        // 记录错误
        Diagnostics::GetInstance().LogFatal(XR_BACKEND_INIT_FAILED,
                                           "Backend initialization failed");
        
        // 生成错误报告
        std::string reportPath = DiagnosticReportGenerator::GetDefaultReportPath();
        std::string report = DiagnosticReportGenerator::GenerateErrorReport(
            XR_BACKEND_INIT_FAILED,
            "Backend initialization failed"
        );
        DiagnosticReportGenerator::SaveToFile(report, reportPath);
        
        printf("Error report saved to: %s\n", reportPath.c_str());
        return false;
    }
    return true;
}
```

#### 2.2 在崩溃处理中生成报告

```cpp
void CrashHandler() {
    // 生成崩溃报告
    std::string report = DiagnosticReportGenerator::GenerateCrashReport();
    DiagnosticReportGenerator::SaveToFile(report, "crash_report.txt");
    
    printf("Crash report saved to crash_report.txt\n");
}
```

#### 2.3 定期生成报告

```cpp
class RenderManager {
private:
    int frameCount_ = 0;
    static constexpr int REPORT_INTERVAL = 1000;  // 每 1000 帧生成一次报告
    
public:
    void RenderFrame() {
        frameCount_++;
        
        // ... 渲染代码 ...
        
        // 定期生成报告
        if (frameCount_ % REPORT_INTERVAL == 0) {
            std::string reportPath = "periodic_report_" + 
                                    std::to_string(frameCount_ / REPORT_INTERVAL) + ".txt";
            DiagnosticReportGenerator::GenerateAndSave(reportPath);
        }
    }
};
```

### 步骤 3：集成到 OpenGLBackend

#### 3.1 修改 OpenGLBackend.h

```cpp
#include "diagnostics/DiagnosticReport.h"

class OpenGLBackend : public IRenderBackend {
private:
    int errorCount_ = 0;
    
public:
    // ... 现有代码 ...
    
    void GenerateErrorReport(const std::string& context) {
        std::string reportPath = "opengl_error_report_" + 
                                std::to_string(errorCount_) + ".txt";
        
        xraphics::diagnostics::ReportOptions options;
        options.sections = xraphics::diagnostics::ReportSections::All();
        options.maxRecentEvents = 100;
        options.maxRecentErrors = 200;
        
        std::string report = xraphics::diagnostics::DiagnosticReportGenerator::Generate(options);
        xraphics::diagnostics::DiagnosticReportGenerator::SaveToFile(report, reportPath);
    }
};
```

#### 3.2 在 Init() 中生成报告

```cpp
bool OpenGLBackend::Init(XrWindowHandle window, const RenderConfig& config) {
    // ... 初始化代码 ...
    
    if (!success) {
        errorCount_++;
        
        // 记录错误
        xraphics::diagnostics::Diagnostics::GetInstance().LogFatal(
            xraphics::diagnostics::XR_BACKEND_INIT_FAILED,
            "OpenGL backend initialization failed"
        );
        
        // 生成错误报告
        GenerateErrorReport("Init");
        
        return false;
    }
    
    return true;
}
```

#### 3.3 在错误时生成报告

```cpp
bool OpenGLBackend::RenderMeshes(const RenderView& view, 
                                const MeshRaster* meshes, 
                                uint32_t meshCount) {
    bool success = /* 渲染逻辑 */;
    
    if (!success) {
        errorCount_++;
        
        // 记录错误
        xraphics::diagnostics::Diagnostics::GetInstance().LogError(
            xraphics::diagnostics::XR_MESH_RENDER_FAILED,
            "Mesh rendering failed"
        );
        
        // 生成错误报告（每 10 个错误生成一次）
        if (errorCount_ % 10 == 0) {
            GenerateErrorReport("RenderMeshes");
        }
    }
    
    return success;
}
```

### 步骤 4：集成到主渲染循环

#### 4.1 在 xfawa_winrt.cpp 中集成

```cpp
#include "diagnostics/DiagnosticReport.h"

// 全局错误计数
static int g_errorCount = 0;

void GeneratePeriodicReport() {
    static int reportCount = 0;
    
    if (++reportCount >= 10) {  // 每 10 次调用生成一次
        std::string reportPath = "render_report_" + 
                                std::to_string(reportCount) + ".txt";
        
        xraphics::diagnostics::ReportOptions options;
        options.sections.includeSceneInfo = false;
        options.sections.includePerformance = true;
        options.maxRecentEvents = 50;
        
        xraphics::diagnostics::DiagnosticReportGenerator::GenerateAndSave(reportPath, options);
        
        reportCount = 0;
    }
}

void WM_PAINTHandler() {
    // ... 渲染代码 ...
    
    if (renderFailed) {
        g_errorCount++;
        
        // 记录错误
        xraphics::diagnostics::Diagnostics::GetInstance().LogError(
            xraphics::diagnostics::XR_MESH_RENDER_FAILED,
            "Render failed in WM_PAINT"
        );
        
        // 生成错误报告
        if (g_errorCount % 5 == 0) {
            std::string reportPath = "error_report_" + 
                                    std::to_string(g_errorCount) + ".txt";
            xraphics::diagnostics::DiagnosticReportGenerator::GenerateAndSave(reportPath);
        }
    }
    
    // 定期生成报告
    GeneratePeriodicReport();
}
```

### 步骤 5：使用报告快照

#### 5.1 在关键点创建快照

```cpp
void ImportantOperation() {
    // 创建快照
    xraphics::diagnostics::DiagnosticReportSnapshot snapshot;
    
    // ... 重要操作 ...
    
    // 如果操作失败，保存快照报告
    if (!success) {
        std::string reportPath = "snapshot_report_" + 
                                std::to_string(snapshot.GetTimestamp()) + ".txt";
        snapshot.SaveToFile(reportPath);
        
        printf("Snapshot report saved to: %s\n", reportPath.c_str());
    }
}
```

#### 5.2 在错误恢复时使用快照

```cpp
void RenderWithRecovery() {
    // 创建快照
    xraphics::diagnostics::DiagnosticReportSnapshot snapshot;
    
    // 尝试渲染
    bool success = RenderMeshes(/* ... */);
    
    if (!success) {
        // 保存失败时的快照
        std::string reportPath = "failed_render_snapshot.txt";
        snapshot.SaveToFile(reportPath);
        
        // 尝试恢复
        TryRecovery();
    }
}
```

### 步骤 6：自定义报告配置

#### 6.1 最小报告（快速诊断）

```cpp
void QuickDiagnostic() {
    std::string report = xraphics::diagnostics::DiagnosticReportGenerator::GenerateMinimal();
    xraphics::diagnostics::DiagnosticReportGenerator::SaveToFile(report, "quick_diagnostic.txt");
}
```

#### 6.2 完整报告（深入分析）

```cpp
void DeepAnalysis() {
    xraphics::diagnostics::ReportOptions options;
    options.sections = xraphics::diagnostics::ReportSections::All();
    options.maxRecentEvents = 200;
    options.maxRecentErrors = 500;
    options.sanitizePaths = true;
    options.reportId = xraphics::diagnostics::DiagnosticReportGenerator::GenerateReportId();
    
    std::string report = xraphics::diagnostics::DiagnosticReportGenerator::Generate(options);
    xraphics::diagnostics::DiagnosticReportGenerator::SaveToFile(report, "deep_analysis.txt");
}
```

#### 6.3 特定部分报告

```cpp
void PerformanceReport() {
    xraphics::diagnostics::ReportOptions options;
    options.sections = xraphics::diagnostics::ReportSections::All();
    options.sections.includeSystemInfo = false;
    options.sections.includePlatformInfo = false;
    options.sections.includeSceneInfo = false;
    options.sections.includePerformance = true;
    options.sections.includeCounters = true;
    
    std::string report = xraphics::diagnostics::DiagnosticReportGenerator::Generate(options);
    xraphics::diagnostics::DiagnosticReportGenerator::SaveToFile(report, "performance_report.txt");
}
```

## 高级用法

### 1. 自动错误报告

```cpp
class ErrorReporter {
public:
    static void OnError(int errorCode, const std::string& message) {
        // 记录错误
        xraphics::diagnostics::Diagnostics::GetInstance().LogError(errorCode, message);
        
        // 自动生成错误报告
        std::string reportPath = xraphics::diagnostics::DiagnosticReportGenerator::GetDefaultReportPath();
        std::string report = xraphics::diagnostics::DiagnosticReportGenerator::GenerateErrorReport(
            errorCode, message
        );
        
        if (xraphics::diagnostics::DiagnosticReportGenerator::SaveToFile(report, reportPath)) {
            printf("Error report saved to: %s\n", reportPath.c_str());
        }
    }
};

// 使用
void SomeFunction() {
    if (!success) {
        ErrorReporter::OnError(XR_RESOURCE_UPLOAD_FAILED, "Resource upload failed");
    }
}
```

### 2. 条件报告生成

```cpp
void ConditionalReportGeneration() {
    static int errorCount = 0;
    static int frameCount = 0;
    
    frameCount++;
    
    // 每 100 帧或每 10 个错误生成一次报告
    if (frameCount % 100 == 0 || errorCount % 10 == 0) {
        std::string reportPath = "conditional_report_" + 
                                std::to_string(frameCount) + ".txt";
        xraphics::diagnostics::DiagnosticReportGenerator::GenerateAndSave(reportPath);
    }
}
```

### 3. 报告压缩和清理

```cpp
void CleanupOldReports() {
    // 清理旧的报告文件
    // 保留最近 10 个报告
    
    const char* reportDir = ".";
    std::vector<std::string> reports;
    
    // 收集所有报告文件
    // ... (实现文件收集逻辑)
    
    // 按时间排序
    // ... (实现排序逻辑)
    
    // 删除旧报告
    for (size_t i = 10; i < reports.size(); ++i) {
        std::remove(reports[i].c_str());
    }
}
```

## 最佳实践

### 1. 报告生成时机

- **错误退出时**：立即生成错误报告
- **崩溃时**：生成崩溃报告
- **定期**：每 N 帧或每 N 秒生成一次
- **手动**：用户请求时生成

### 2. 报告存储

```cpp
// 使用时间戳命名
std::string reportPath = "report_" + 
                        std::to_string(std::time(nullptr)) + ".txt";

// 使用专用目录
std::string reportDir = "xraphics_reports";
std::string reportPath = reportDir + "/report.txt";

// 定期清理
void CleanupOldReports() {
    // 保留最近 10 个报告
}
```

### 3. 报告内容

- **快速诊断**：使用最小报告
- **深入分析**：使用完整报告
- **性能分析**：只包含性能部分
- **错误分析**：包含错误和事件部分

### 4. 用户提交

```cpp
void PromptUserToSubmitReport() {
    printf("An error occurred. A diagnostic report has been saved.\n");
    printf("Please consider submitting this report to help improve xraphics.\n");
    printf("Report location: %s\n", reportPath.c_str());
    printf("\n");
    printf("Before submitting, please review the report and remove any\n");
    printf("sensitive information you do not want to share.\n");
}
```

## 调试技巧

### 1. 查看生成的报告

```bash
# 查看最近的报告
ls -lt *.txt | head -10

# 查看报告内容
cat report.txt

# 查看错误报告
cat error_report_*.txt
```

### 2. 分析报告

```cpp
// 读取报告
std::string report = ReadFile("report.txt");

// 分析报告内容
// ... (实现分析逻辑)
```

### 3. 比较报告

```cpp
// 比较两个报告的差异
void CompareReports(const std::string& report1, const std::string& report2) {
    // ... (实现比较逻辑)
}
```

## 故障排除

### 问题：报告生成失败

**解决方案**：
1. 检查磁盘空间
2. 检查文件权限
3. 检查目录是否存在
4. 检查路径是否有效

### 问题：报告内容不完整

**解决方案**：
1. 检查 ReportSections 配置
2. 检查日志级别
3. 检查诊断系统是否初始化

### 问题：报告文件太大

**解决方案**：
1. 减少 maxRecentEvents
2. 减少 maxRecentErrors
3. 使用最小报告
4. 排除不必要的部分

## 示例代码

完整的示例代码请查看：
- `DiagnosticReportExample.cpp` - 10 个完整示例
- `TestCompleteSystem.cpp` - 完整系统测试

## 下一步

- 阅读 `Phase4_Summary.md` 了解完成情况
- 查看 `DiagnosticReport.h` 了解完整 API
- 参考实际代码中的集成示例

## 支持

如有问题，请提交 Issue 到项目仓库。