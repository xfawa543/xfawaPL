#pragma once
// DiagnosticEvent.h — Xraphics diagnostic event definitions
// Unified event structure for all diagnostic categories.

#include <cstdint>
#include <string>

namespace xraphics {
namespace diagnostics {

// Log severity levels (ordered from least to most severe)
enum class LogLevel : uint8_t {
    TRACE = 0,    // Extremely detailed execution events
    DEBUG = 1,    // Development debug information
    INFO = 2,     // Normal state changes
    WARNING = 3,  // Abnormal but can continue
    ERROR = 4,    // Operation failed or explicit error
    FATAL = 5     // Cannot safely continue
};

// Diagnostic categories
enum class LogCategory : uint8_t {
    SYSTEM = 0,       // System information
    ENGINE = 1,       // Engine version and build info
    PLATFORM = 2,     // Platform and window system
    BACKEND = 3,      // Backend status and selection
    DEVICE = 4,       // Device capabilities
    RESOURCE = 5,     // Resource lifecycle
    SHADER = 6,       // Shader compilation and linking
    SCENE = 7,        // Scene statistics
    SDF = 8,          // SDF rendering
    MESH = 9,         // Mesh rendering
    MATERIAL = 10,    // Material system
    LIGHTING = 11,    // Lighting system
    RENDER = 12,      // Render stages
    PRESENT = 13,     // Present and swap
    PERFORMANCE = 14, // Performance statistics
    VALIDATION = 15,  // CPU/GPU validation
    WARNING = 16,     // Warnings
    ERROR = 17,       // Errors
    CRASH = 18        // Crash information
};

// Convert log level to string
inline const char* LogLevelToString(LogLevel level) {
    switch (level) {
        case LogLevel::TRACE: return "TRACE";
        case LogLevel::DEBUG: return "DEBUG";
        case LogLevel::INFO: return "INFO";
        case LogLevel::WARNING: return "WARNING";
        case LogLevel::ERROR: return "ERROR";
        case LogLevel::FATAL: return "FATAL";
        default: return "UNKNOWN";
    }
}

// Convert log category to string
inline const char* LogCategoryToString(LogCategory category) {
    switch (category) {
        case LogCategory::SYSTEM: return "SYSTEM";
        case LogCategory::ENGINE: return "ENGINE";
        case LogCategory::PLATFORM: return "PLATFORM";
        case LogCategory::BACKEND: return "BACKEND";
        case LogCategory::DEVICE: return "DEVICE";
        case LogCategory::RESOURCE: return "RESOURCE";
        case LogCategory::SHADER: return "SHADER";
        case LogCategory::SCENE: return "SCENE";
        case LogCategory::SDF: return "SDF";
        case LogCategory::MESH: return "MESH";
        case LogCategory::MATERIAL: return "MATERIAL";
        case LogCategory::LIGHTING: return "LIGHTING";
        case LogCategory::RENDER: return "RENDER";
        case LogCategory::PRESENT: return "PRESENT";
        case LogCategory::PERFORMANCE: return "PERFORMANCE";
        case LogCategory::VALIDATION: return "VALIDATION";
        case LogCategory::WARNING: return "WARNING";
        case LogCategory::ERROR: return "ERROR";
        case LogCategory::CRASH: return "CRASH";
        default: return "UNKNOWN";
    }
}

// Diagnostic event structure
struct DiagnosticEvent {
    uint64_t timestamp;           // Milliseconds since process start
    LogLevel level;               // Severity level
    LogCategory category;         // Event category
    int errorCode;                // Error code (0 for non-error events)
    uint64_t frameNumber;         // Frame number (0 if not applicable)
    std::string eventIdentifier;  // Event identifier (e.g., "backend_initialized")
    std::string message;          // Human-readable message
    std::string backend;          // Backend name (if applicable)
    std::string details;          // Additional details (JSON or structured data)
    
    DiagnosticEvent() 
        : timestamp(0), level(LogLevel::INFO), category(LogCategory::SYSTEM),
          errorCode(0), frameNumber(0) {}
};

// Render stage identifiers
enum class RenderStage : uint8_t {
    BEGIN_FRAME = 0,
    SCENE_UPDATE = 1,
    RESOURCE_UPDATE = 2,
    SDF_RENDER = 3,
    MESH_RENDER = 4,
    LIGHTING = 5,
    POST_PROCESS = 6,
    ANTI_ALIASING = 7,
    PRESENT = 8,
    END_FRAME = 9
};

// Convert render stage to string
inline const char* RenderStageToString(RenderStage stage) {
    switch (stage) {
        case RenderStage::BEGIN_FRAME: return "BeginFrame";
        case RenderStage::SCENE_UPDATE: return "SceneUpdate";
        case RenderStage::RESOURCE_UPDATE: return "ResourceUpdate";
        case RenderStage::SDF_RENDER: return "SDFRender";
        case RenderStage::MESH_RENDER: return "MeshRender";
        case RenderStage::LIGHTING: return "Lighting";
        case RenderStage::POST_PROCESS: return "PostProcess";
        case RenderStage::ANTI_ALIASING: return "AntiAliasing";
        case RenderStage::PRESENT: return "Present";
        case RenderStage::END_FRAME: return "EndFrame";
        default: return "Unknown";
    }
}

} // namespace diagnostics
} // namespace xraphics