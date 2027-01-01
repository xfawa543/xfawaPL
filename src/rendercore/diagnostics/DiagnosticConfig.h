#pragma once
// DiagnosticConfig.h — Xraphics diagnostic system configuration
// Controls diagnostic behavior via environment variables and runtime settings.

#include <string>
#include "DiagnosticEvent.h"

namespace xraphics {
namespace diagnostics {

// Diagnostic modes
enum class DiagnosticMode : uint8_t {
    OFF = 0,      // Disable non-essential diagnostics
    ERROR = 1,    // Only errors and critical warnings
    NORMAL = 2,   // Standard diagnostic mode (default)
    DEBUG = 3,    // Detailed debug information
    TRACE = 4     // Extremely detailed (performance impact)
};

// Configuration structure
struct DiagnosticConfig {
    // Diagnostic mode (from XFAWA_XRAPHICS_LOG environment variable)
    DiagnosticMode mode = DiagnosticMode::NORMAL;
    
    // Log level threshold (derived from mode, but can be overridden)
    LogLevel minLevel = LogLevel::INFO;
    
    // Output destinations
    bool enableConsole = true;           // Console output
    bool enableFile = true;              // File output
    bool enableRingBuffer = true;        // In-memory ring buffer
    
    // File output settings
    std::string logDirectory;            // Log directory (from XFAWA_XRAPHICS_LOG_DIR)
    std::string logFileName;             // Log file name (auto-generated if empty)
    bool appendToFile = true;            // Append to existing log file
    
    // Ring buffer settings
    size_t ringBufferCapacity = 512;     // Number of events to keep
    size_t errorRingBufferCapacity = 128; // Separate buffer for errors
    
    // Performance settings
    bool enablePerformanceStats = true;  // Enable performance counters
    bool enableFrameProfiling = false;   // Enable per-frame profiling (debug only)
    
    // Report settings
    bool generateReportOnError = true;   // Auto-generate report on error
    bool generateReportOnCrash = true;   // Auto-generate report on crash
    std::string reportDirectory;         // Report directory
    
    // Privacy settings
    bool sanitizePaths = true;           // Remove user paths from logs
    bool includeSourceLocations = false; // Include file/line in debug mode
    
    // Validation settings (reserved for future CPU/GPU consistency validation)
    bool enableValidation = false;       // XFAWA_XRAPHICS_VERIFY=1
    
    // Parse environment variables and configure
    static DiagnosticConfig FromEnvironment();
    
    // Check if a log level should be output
    bool ShouldLog(LogLevel level) const {
        return static_cast<uint8_t>(level) >= static_cast<uint8_t>(minLevel);
    }
    
    // Check if a specific category is enabled
    bool IsCategoryEnabled(LogCategory category) const {
        // In OFF mode, only ERROR and FATAL are logged
        if (mode == DiagnosticMode::OFF) {
            return category == LogCategory::ERROR || 
                   category == LogCategory::CRASH ||
                   category == LogCategory::WARNING;
        }
        
        // In ERROR mode, only errors and critical warnings
        if (mode == DiagnosticMode::ERROR) {
            return category == LogCategory::ERROR || 
                   category == LogCategory::CRASH ||
                   category == LogCategory::WARNING;
        }
        
        // In NORMAL mode, most categories are enabled except TRACE
        if (mode == DiagnosticMode::NORMAL) {
            return category != LogCategory::VALIDATION;
        }
        
        // DEBUG and TRACE modes enable all categories
        return true;
    }
};

} // namespace diagnostics
} // namespace xraphics