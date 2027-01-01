#pragma once
// DiagnosticReport.h — Xraphics diagnostic report generation
// Generates comprehensive diagnostic reports for debugging and issue reporting.

#include "Diagnostics.h"
#include "DiagnosticCounters.h"
#include "DiagnosticPlatform.h"
#include <string>
#include <vector>
#include <sstream>

namespace xraphics {
namespace diagnostics {

// Report format options
enum class ReportFormat : uint8_t {
    TEXT,           // Plain text format
    STRUCTURED,     // Structured format (future JSON support)
    MINIMAL         // Minimal format (key information only)
};

// Report sections to include
struct ReportSections {
    bool includeHeader = true;
    bool includeEngineInfo = true;
    bool includeSystemInfo = true;
    bool includePlatformInfo = true;
    bool includeBackendInfo = true;
    bool includeDeviceInfo = true;
    bool includeConfiguration = true;
    bool includeSceneInfo = true;
    bool includePerformance = true;
    bool includeCounters = true;
    bool includeLastError = true;
    bool includeCrashInfo = true;
    bool includeRecentEvents = true;
    bool includeRecentErrors = true;
    bool includeLimitations = true;
    
    // Include all sections
    static ReportSections All() {
        ReportSections sections;
        sections.includeHeader = true;
        sections.includeEngineInfo = true;
        sections.includeSystemInfo = true;
        sections.includePlatformInfo = true;
        sections.includeBackendInfo = true;
        sections.includeDeviceInfo = true;
        sections.includeConfiguration = true;
        sections.includeSceneInfo = true;
        sections.includePerformance = true;
        sections.includeCounters = true;
        sections.includeLastError = true;
        sections.includeCrashInfo = true;
        sections.includeRecentEvents = true;
        sections.includeRecentErrors = true;
        sections.includeLimitations = true;
        return sections;
    }
    
    // Minimal report (key information only)
    static ReportSections Minimal() {
        ReportSections sections;
        sections.includeHeader = true;
        sections.includeEngineInfo = true;
        sections.includeSystemInfo = true;
        sections.includeBackendInfo = true;
        sections.includeCounters = true;
        sections.includeLastError = true;
        sections.includeRecentErrors = true;
        return sections;
    }
};

// Report generation options
struct ReportOptions {
    ReportFormat format = ReportFormat::TEXT;
    ReportSections sections = ReportSections::All();
    size_t maxRecentEvents = 50;
    size_t maxRecentErrors = 100;
    bool sanitizePaths = true;
    bool includeTimestamp = true;
    std::string reportId;  // Optional unique report identifier
};

// Diagnostic report generator
class DiagnosticReportGenerator {
public:
    // Generate a report with default options
    static std::string Generate();
    
    // Generate a report with custom options
    static std::string Generate(const ReportOptions& options);
    
    // Generate a report and save to file
    static bool GenerateAndSave(const std::string& filePath, 
                               const ReportOptions& options = ReportOptions());
    
    // Generate a minimal report
    static std::string GenerateMinimal();
    
    // Generate a report for error exit
    static std::string GenerateErrorReport(int errorCode, const std::string& errorMessage);
    
    // Generate a report for crash
    static std::string GenerateCrashReport();
    
    // Save report to file
    static bool SaveToFile(const std::string& report, const std::string& filePath);
    
    // Get the default report file path
    static std::string GetDefaultReportPath();
    
    // Generate a unique report ID
    static std::string GenerateReportId();

private:
    // Section generators
    static void GenerateHeader(std::ostringstream& oss, const ReportOptions& options);
    static void GenerateEngineInfo(std::ostringstream& oss, const ReportOptions& options);
    static void GenerateSystemInfo(std::ostringstream& oss, const ReportOptions& options);
    static void GeneratePlatformInfo(std::ostringstream& oss, const ReportOptions& options);
    static void GenerateBackendInfo(std::ostringstream& oss, const ReportOptions& options);
    static void GenerateDeviceInfo(std::ostringstream& oss, const ReportOptions& options);
    static void GenerateConfiguration(std::ostringstream& oss, const ReportOptions& options);
    static void GenerateSceneInfo(std::ostringstream& oss, const ReportOptions& options);
    static void GeneratePerformance(std::ostringstream& oss, const ReportOptions& options);
    static void GenerateCounters(std::ostringstream& oss, const ReportOptions& options);
    static void GenerateLastError(std::ostringstream& oss, const ReportOptions& options);
    static void GenerateCrashInfo(std::ostringstream& oss, const ReportOptions& options);
    static void GenerateRecentEvents(std::ostringstream& oss, const ReportOptions& options);
    static void GenerateRecentErrors(std::ostringstream& oss, const ReportOptions& options);
    static void GenerateLimitations(std::ostringstream& oss, const ReportOptions& options);
    
    // Utility functions
    static std::string SanitizePath(const std::string& path);
    static std::string FormatTimestamp();
    static std::string GetFieldOrUnavailable(const std::string& value);
    static std::string GetFieldOrNone(const std::string& value);
    static std::string GetFieldOrDisabled(const std::string& value);
};

// Report snapshot (captures current state for later analysis)
class DiagnosticReportSnapshot {
public:
    DiagnosticReportSnapshot()
        : timestamp_(Diagnostics::GetInstance().GetConfig().mode != DiagnosticMode::OFF ?
                     0 : 0) {
        CaptureState();
    }
    
    // Generate report from snapshot
    std::string GenerateReport() const;
    
    // Save snapshot report to file
    bool SaveToFile(const std::string& filePath) const;
    
    // Get timestamp
    uint64_t GetTimestamp() const { return timestamp_; }
    
    // Get report ID
    const std::string& GetReportId() const { return reportId_; }

private:
    void CaptureState();
    
    uint64_t timestamp_;
    std::string reportId_;
    
    // Captured state
    SystemInfo systemInfo_;
    PlatformInfo platformInfo_;
    DiagnosticCounters counters_;
    std::vector<DiagnosticEvent> recentEvents_;
    std::vector<DiagnosticEvent> recentErrors_;
    CrashInfo crashInfo_;
};

} // namespace diagnostics
} // namespace xraphics