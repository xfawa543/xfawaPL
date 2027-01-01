#pragma once
// DiagnosticErrorCodes.h — Xraphics unified error code system
// Stable error codes for diagnostic reporting. Error codes are separate from
// human-readable messages to enable automated analysis.

#include <cstdint>

namespace xraphics {
namespace diagnostics {

// Success
constexpr int XR_SUCCESS = 0;

// System errors
constexpr int XR_SYSTEM_INFO_FAILED = 1001;
constexpr int XR_PLATFORM_INIT_FAILED = 1002;
constexpr int XR_WINDOW_CREATE_FAILED = 1003;
constexpr int XR_CONTEXT_CREATE_FAILED = 1004;

// Backend errors
constexpr int XR_BACKEND_NOT_AVAILABLE = 2001;
constexpr int XR_BACKEND_INIT_FAILED = 2002;
constexpr int XR_BACKEND_SHUTDOWN_FAILED = 2003;
constexpr int XR_BACKEND_UNSUPPORTED = 2004;

// Device errors
constexpr int XR_DEVICE_QUERY_FAILED = 3001;
constexpr int XR_DEVICE_UNSUPPORTED = 3002;
constexpr int XR_DEVICE_CAPABILITY_INSUFFICIENT = 3003;

// Resource errors
constexpr int XR_RESOURCE_CREATE_FAILED = 4001;
constexpr int XR_RESOURCE_UPLOAD_FAILED = 4002;
constexpr int XR_RESOURCE_UPDATE_FAILED = 4003;
constexpr int XR_RESOURCE_DESTROY_FAILED = 4004;
constexpr int XR_RESOURCE_OUT_OF_MEMORY = 4005;

// Shader errors
constexpr int XR_SHADER_COMPILE_FAILED = 5001;
constexpr int XR_SHADER_LINK_FAILED = 5002;
constexpr int XR_SHADER_UNSUPPORTED_VERSION = 5003;

// Scene errors
constexpr int XR_SCENE_LOAD_FAILED = 6001;
constexpr int XR_SCENE_UPDATE_FAILED = 6002;
constexpr int XR_SCENE_INVALID_STATE = 6003;

// Render errors
constexpr int XR_SDF_RENDER_FAILED = 7001;
constexpr int XR_MESH_RENDER_FAILED = 7002;
constexpr int XR_LIGHTING_FAILED = 7003;
constexpr int XR_POSTPROCESS_FAILED = 7004;
constexpr int XR_AA_FAILED = 7005;

// Present errors
constexpr int XR_PRESENT_FAILED = 8001;
constexpr int XR_SWAP_FAILED = 8002;
constexpr int XR_FRAME_FAILED = 8003;

// Diagnostic system errors
constexpr int XR_DIAGNOSTIC_IO_FAILED = 9001;
constexpr int XR_DIAGNOSTIC_BUFFER_OVERFLOW = 9002;
constexpr int XR_DIAGNOSTIC_CONFIG_ERROR = 9003;

// Internal errors
constexpr int XR_INTERNAL_ERROR = 10001;
constexpr int XR_UNKNOWN_ERROR = 10002;

// Convert error code to human-readable message
inline const char* GetErrorMessage(int code) {
    switch (code) {
        case XR_SUCCESS: return "Success";
        case XR_SYSTEM_INFO_FAILED: return "Failed to query system information";
        case XR_PLATFORM_INIT_FAILED: return "Platform initialization failed";
        case XR_WINDOW_CREATE_FAILED: return "Window creation failed";
        case XR_CONTEXT_CREATE_FAILED: return "Graphics context creation failed";
        case XR_BACKEND_NOT_AVAILABLE: return "Backend not available";
        case XR_BACKEND_INIT_FAILED: return "Backend initialization failed";
        case XR_BACKEND_SHUTDOWN_FAILED: return "Backend shutdown failed";
        case XR_BACKEND_UNSUPPORTED: return "Backend unsupported";
        case XR_DEVICE_QUERY_FAILED: return "Device query failed";
        case XR_DEVICE_UNSUPPORTED: return "Device unsupported";
        case XR_DEVICE_CAPABILITY_INSUFFICIENT: return "Device capability insufficient";
        case XR_RESOURCE_CREATE_FAILED: return "Resource creation failed";
        case XR_RESOURCE_UPLOAD_FAILED: return "Resource upload failed";
        case XR_RESOURCE_UPDATE_FAILED: return "Resource update failed";
        case XR_RESOURCE_DESTROY_FAILED: return "Resource destruction failed";
        case XR_RESOURCE_OUT_OF_MEMORY: return "Out of memory";
        case XR_SHADER_COMPILE_FAILED: return "Shader compilation failed";
        case XR_SHADER_LINK_FAILED: return "Shader linking failed";
        case XR_SHADER_UNSUPPORTED_VERSION: return "Shader version unsupported";
        case XR_SCENE_LOAD_FAILED: return "Scene load failed";
        case XR_SCENE_UPDATE_FAILED: return "Scene update failed";
        case XR_SCENE_INVALID_STATE: return "Invalid scene state";
        case XR_SDF_RENDER_FAILED: return "SDF rendering failed";
        case XR_MESH_RENDER_FAILED: return "Mesh rendering failed";
        case XR_LIGHTING_FAILED: return "Lighting failed";
        case XR_POSTPROCESS_FAILED: return "Post-processing failed";
        case XR_AA_FAILED: return "Anti-aliasing failed";
        case XR_PRESENT_FAILED: return "Present failed";
        case XR_SWAP_FAILED: return "Buffer swap failed";
        case XR_FRAME_FAILED: return "Frame rendering failed";
        case XR_DIAGNOSTIC_IO_FAILED: return "Diagnostic I/O failed";
        case XR_DIAGNOSTIC_BUFFER_OVERFLOW: return "Diagnostic buffer overflow";
        case XR_DIAGNOSTIC_CONFIG_ERROR: return "Diagnostic configuration error";
        case XR_INTERNAL_ERROR: return "Internal error";
        case XR_UNKNOWN_ERROR: return "Unknown error";
        default: return "Unrecognized error code";
    }
}

} // namespace diagnostics
} // namespace xraphics