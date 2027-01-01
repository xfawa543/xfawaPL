// DiagnosticReportExample.cpp — Example of using the diagnostic report system
// Demonstrates report generation, snapshots, and error/crash reports

#include "DiagnosticReport.h"
#include "Diagnostics.h"
#include "DiagnosticIntegration.h"
#include <cstdio>
#include <thread>
#include <chrono>

using namespace xraphics::diagnostics;

// Example 1: Basic report generation
void ExampleBasicReport() {
    printf("\n=== Example 1: Basic Report Generation ===\n");
    
    Diagnostics& diag = Diagnostics::GetInstance();
    if (!diag.IsInitialized()) {
        diag.Initialize();
    }
    
    // Log some events first
    diag.LogSystemInfo("System initialized");
    diag.LogBackendInfo("OpenGL", "Backend initialized successfully");
    diag.LogWarning("This is a test warning");
    diag.LogError(XR_RESOURCE_UPLOAD_FAILED, "Test error for report");
    
    // Generate a basic report
    std::string report = DiagnosticReportGenerator::Generate();
    
    printf("Generated report (%zu bytes)\n", report.length());
    printf("\n--- Report Preview (first 1500 chars) ---\n");
    printf("%s\n", report.substr(0, 1500).c_str());
    printf("--- End Preview ---\n");
    
    // Save report to file
    if (DiagnosticReportGenerator::GenerateAndSave("basic_report.txt")) {
        printf("\nReport saved to basic_report.txt\n");
    } else {
        printf("\nFailed to save report\n");
    }
    
    printf("Basic report generation example completed\n");
}

// Example 2: Minimal report
void ExampleMinimalReport() {
    printf("\n=== Example 2: Minimal Report ===\n");
    
    // Generate a minimal report (key information only)
    std::string report = DiagnosticReportGenerator::GenerateMinimal();
    
    printf("Generated minimal report (%zu bytes)\n", report.length());
    printf("\n--- Minimal Report ---\n");
    printf("%s\n", report.c_str());
    printf("--- End Report ---\n");
    
    // Save minimal report
    DiagnosticReportGenerator::GenerateAndSave("minimal_report.txt", 
                                               ReportOptions());
    
    printf("Minimal report example completed\n");
}

// Example 3: Custom report with specific sections
void ExampleCustomReport() {
    printf("\n=== Example 3: Custom Report ===\n");
    
    ReportOptions options;
    options.format = ReportFormat::TEXT;
    options.sections = ReportSections::All();
    options.sections.includeSceneInfo = false;  // Skip scene info
    options.sections.includePerformance = false; // Skip performance
    options.maxRecentEvents = 20;
    options.maxRecentErrors = 50;
    options.sanitizePaths = true;
    options.reportId = DiagnosticReportGenerator::GenerateReportId();
    
    std::string report = DiagnosticReportGenerator::Generate(options);
    
    printf("Generated custom report (%zu bytes)\n", report.length());
    printf("Report ID: %s\n", options.reportId.c_str());
    
    DiagnosticReportGenerator::SaveToFile(report, "custom_report.txt");
    printf("Custom report saved to custom_report.txt\n");
    
    printf("Custom report example completed\n");
}

// Example 4: Error report
void ExampleErrorReport() {
    printf("\n=== Example 4: Error Report ===\n");
    
    // Simulate an error
    int errorCode = XR_MESH_RENDER_FAILED;
    std::string errorMessage = "Mesh rendering failed: invalid geometry data";
    
    // Generate error report
    std::string report = DiagnosticReportGenerator::GenerateErrorReport(errorCode, errorMessage);
    
    printf("Generated error report (%zu bytes)\n", report.length());
    printf("\n--- Error Report ---\n");
    printf("%s\n", report.c_str());
    printf("--- End Report ---\n");
    
    // Save error report
    std::string errorReportPath = "error_report_" + 
                                 std::to_string(errorCode) + ".txt";
    DiagnosticReportGenerator::SaveToFile(report, errorReportPath);
    printf("\nError report saved to %s\n", errorReportPath.c_str());
    
    printf("Error report example completed\n");
}

// Example 5: Crash report
void ExampleCrashReport() {
    printf("\n=== Example 5: Crash Report ===\n");
    
    // Generate crash report
    std::string report = DiagnosticReportGenerator::GenerateCrashReport();
    
    printf("Generated crash report (%zu bytes)\n", report.length());
    printf("\n--- Crash Report Preview (first 1000 chars) ---\n");
    printf("%s\n", report.substr(0, 1000).c_str());
    printf("--- End Preview ---\n");
    
    // Save crash report
    DiagnosticReportGenerator::SaveToFile(report, "crash_report.txt");
    printf("\nCrash report saved to crash_report.txt\n");
    
    printf("Crash report example completed\n");
}

// Example 6: Report snapshot
void ExampleReportSnapshot() {
    printf("\n=== Example 6: Report Snapshot ===\n");
    
    // Log some events
    Diagnostics& diag = Diagnostics::GetInstance();
    diag.LogSystemInfo("Snapshot test - event 1");
    diag.LogBackendInfo("OpenGL", "Snapshot test - event 2");
    
    // Create a snapshot (captures current state)
    DiagnosticReportSnapshot snapshot;
    
    printf("Snapshot created\n");
    printf("Snapshot ID: %s\n", snapshot.GetReportId().c_str());
    printf("Snapshot timestamp: %llu ms\n", snapshot.GetTimestamp());
    
    // Log more events (after snapshot)
    diag.LogSystemInfo("Snapshot test - event 3 (after snapshot)");
    
    // Generate report from snapshot (shows state at snapshot time)
    std::string report = snapshot.GenerateReport();
    
    printf("\nSnapshot report (%zu bytes)\n", report.length());
    printf("\n--- Snapshot Report Preview (first 1000 chars) ---\n");
    printf("%s\n", report.substr(0, 1000).c_str());
    printf("--- End Preview ---\n");
    
    // Save snapshot report
    snapshot.SaveToFile("snapshot_report.txt");
    printf("\nSnapshot report saved to snapshot_report.txt\n");
    
    printf("Report snapshot example completed\n");
}

// Example 7: Automatic error exit report
void ExampleAutomaticErrorReport() {
    printf("\n=== Example 7: Automatic Error Exit Report ===\n");
    
    // Simulate a critical error scenario
    printf("Simulating critical error...\n");
    
    int errorCode = XR_BACKEND_INIT_FAILED;
    std::string errorMessage = "OpenGL backend initialization failed: no compatible device";
    
    // Log the error
    Diagnostics::GetInstance().LogFatal(errorCode, errorMessage);
    
    // Generate error report automatically
    std::string reportPath = DiagnosticReportGenerator::GetDefaultReportPath();
    std::string report = DiagnosticReportGenerator::GenerateErrorReport(errorCode, errorMessage);
    
    if (DiagnosticReportGenerator::SaveToFile(report, reportPath)) {
        printf("Error report automatically saved to: %s\n", reportPath.c_str());
    } else {
        printf("Failed to save error report\n");
    }
    
    printf("Automatic error exit report example completed\n");
}

// Example 8: Report with integration layer
void ExampleReportWithIntegration() {
    printf("\n=== Example 8: Report with Integration Layer ===\n");
    
    Diagnostics& diag = Diagnostics::GetInstance();
    
    // Use integration layer to log various events
    DiagnosticIntegration::LogBackendInit("OpenGL", true);
    DiagnosticIntegration::LogOpenGLDevice(
        "NVIDIA Corporation",
        "NVIDIA GeForce RTX 3080/PCIe/SSE2",
        "4.6.0 NVIDIA 472.12",
        "4.60 NVIDIA"
    );
    
    DiagnosticIntegration::LogShaderCompilation("vertex", "mesh_shader.vert", true);
    DiagnosticIntegration::LogShaderCompilation(
        "fragment", "mesh_shader.frag", false,
        "ERROR: 0:15: '' : syntax error"
    );
    
    DiagnosticIntegration::LogResourceOperation("Create", "Texture", "texture_001", true);
    DiagnosticIntegration::LogResourceOperation(
        "Upload", "Texture", "texture_002", false, "Out of memory"
    );
    
    DiagnosticIntegration::LogPerformanceMetrics("OpenGL", 60.0, 16.67, 12.5, 8.3);
    
    // Generate report with all this information
    std::string report = DiagnosticReportGenerator::Generate();
    
    printf("Generated integration report (%zu bytes)\n", report.length());
    
    DiagnosticReportGenerator::SaveToFile(report, "integration_report.txt");
    printf("Integration report saved to integration_report.txt\n");
    
    printf("Report with integration example completed\n");
}

// Example 9: Multiple report formats
void ExampleReportFormats() {
    printf("\n=== Example 9: Report Formats ===\n");
    
    // Text format (default)
    ReportOptions textOptions;
    textOptions.format = ReportFormat::TEXT;
    std::string textReport = DiagnosticReportGenerator::Generate(textOptions);
    DiagnosticReportGenerator::SaveToFile(textReport, "report_text.txt");
    printf("Text report saved (%zu bytes)\n", textReport.length());
    
    // Structured format (future JSON support)
    ReportOptions structuredOptions;
    structuredOptions.format = ReportFormat::STRUCTURED;
    std::string structuredReport = DiagnosticReportGenerator::Generate(structuredOptions);
    DiagnosticReportGenerator::SaveToFile(structuredReport, "report_structured.txt");
    printf("Structured report saved (%zu bytes)\n", structuredReport.length());
    
    // Minimal format
    ReportOptions minimalOptions;
    minimalOptions.format = ReportFormat::MINIMAL;
    minimalOptions.sections = ReportSections::Minimal();
    std::string minimalReport = DiagnosticReportGenerator::Generate(minimalOptions);
    DiagnosticReportGenerator::SaveToFile(minimalReport, "report_minimal.txt");
    printf("Minimal report saved (%zu bytes)\n", minimalReport.length());
    
    printf("Report formats example completed\n");
}

// Example 10: Report in a real render scenario
void ExampleReportInRenderScenario() {
    printf("\n=== Example 10: Report in Render Scenario ===\n");
    
    Diagnostics& diag = Diagnostics::GetInstance();
    
    // Simulate a render scenario with errors
    printf("Simulating render scenario...\n");
    
    // Successful operations
    DiagnosticIntegration::LogBackendInit("OpenGL", true);
    DiagnosticIntegration::LogShaderCompilation("vertex", "shader_001", true);
    DiagnosticIntegration::LogResourceOperation("Create", "Texture", "tex_001", true);
    
    // Failed operations
    DiagnosticIntegration::LogShaderCompilation(
        "fragment", "shader_002", false,
        "Compilation error at line 42"
    );
    DiagnosticIntegration::LogResourceOperation(
        "Upload", "Texture", "tex_002", false,
        "Out of memory"
    );
    
    // Warnings
    diag.LogWarning("Texture quality reduced due to memory constraints");
    diag.LogWarning("Frame rate below target: 45 FPS");
    
    // Generate comprehensive report
    ReportOptions options;
    options.sections = ReportSections::All();
    options.maxRecentEvents = 100;
    options.maxRecentErrors = 200;
    options.reportId = DiagnosticReportGenerator::GenerateReportId();
    
    std::string report = DiagnosticReportGenerator::Generate(options);
    
    printf("\nGenerated comprehensive report (%zu bytes)\n", report.length());
    printf("Report ID: %s\n", options.reportId.c_str());
    
    // Save report
    std::string reportPath = "render_scenario_report.txt";
    DiagnosticReportGenerator::SaveToFile(report, reportPath);
    printf("Report saved to %s\n", reportPath.c_str());
    
    printf("Report in render scenario example completed\n");
}

int main(int argc, char* argv[]) {
    printf("========================================\n");
    printf("Xraphics Diagnostic Report Examples\n");
    printf("========================================\n");
    
    // Initialize diagnostic system
    Diagnostics& diag = Diagnostics::GetInstance();
    if (!diag.Initialize()) {
        printf("Failed to initialize diagnostic system\n");
        return 1;
    }
    
    printf("Diagnostic system initialized\n");
    
    // Run all examples
    ExampleBasicReport();
    ExampleMinimalReport();
    ExampleCustomReport();
    ExampleErrorReport();
    ExampleCrashReport();
    ExampleReportSnapshot();
    ExampleAutomaticErrorReport();
    ExampleReportWithIntegration();
    ExampleReportFormats();
    ExampleReportInRenderScenario();
    
    // Shutdown
    diag.Shutdown();
    
    printf("\n========================================\n");
    printf("All report examples completed\n");
    printf("Generated files:\n");
    printf("  - basic_report.txt\n");
    printf("  - minimal_report.txt\n");
    printf("  - custom_report.txt\n");
    printf("  - error_report_*.txt\n");
    printf("  - crash_report.txt\n");
    printf("  - snapshot_report.txt\n");
    printf("  - integration_report.txt\n");
    printf("  - report_text.txt\n");
    printf("  - report_structured.txt\n");
    printf("  - report_minimal.txt\n");
    printf("  - render_scenario_report.txt\n");
    printf("========================================\n");
    
    return 0;
}