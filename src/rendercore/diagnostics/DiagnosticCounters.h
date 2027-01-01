#pragma once
// DiagnosticCounters.h — Xraphics diagnostic counters
// Tracks success/failure counts for various operations.
// Preserves existing counters from xr_diag_launch.cpp and adds new ones.

#include <atomic>
#include <string>
#include <vector>

namespace xraphics {
namespace diagnostics {

// Counter types for tracking operations
enum class CounterType : uint8_t {
    // Existing counters from xr_diag_launch.cpp
    PAINT_COUNT,
    MESH_FRAME_COUNT,
    ACTIVE_TRUE_COUNT,
    ACTIVE_FALSE_COUNT,
    RENDER_MESHES_COUNT,
    RENDER_MESHES_OK,
    PRESENT_COUNT,
    SWAP_OK,
    SWAP_FAIL,
    
    // New counters for enhanced diagnostics
    BACKEND_INIT_SUCCESS,
    BACKEND_INIT_FAIL,
    
    RESOURCE_CREATE_SUCCESS,
    RESOURCE_CREATE_FAIL,
    RESOURCE_UPLOAD_SUCCESS,
    RESOURCE_UPLOAD_FAIL,
    RESOURCE_DESTROY_SUCCESS,
    RESOURCE_DESTROY_FAIL,
    
    SHADER_COMPILE_SUCCESS,
    SHADER_COMPILE_FAIL,
    SHADER_LINK_SUCCESS,
    SHADER_LINK_FAIL,
    
    SDF_RENDER_SUCCESS,
    SDF_RENDER_FAIL,
    MESH_RENDER_SUCCESS,
    MESH_RENDER_FAIL,
    
    FRAME_BEGIN_COUNT,
    FRAME_END_COUNT,
    FRAME_ERROR_COUNT,
    
    WARNING_COUNT,
    ERROR_COUNT,
    FATAL_COUNT
};

// Convert counter type to string name
inline const char* CounterTypeToString(CounterType type) {
    switch (type) {
        case CounterType::PAINT_COUNT: return "paint";
        case CounterType::MESH_FRAME_COUNT: return "meshFrame";
        case CounterType::ACTIVE_TRUE_COUNT: return "activeTrue";
        case CounterType::ACTIVE_FALSE_COUNT: return "activeFalse";
        case CounterType::RENDER_MESHES_COUNT: return "renderMeshes";
        case CounterType::RENDER_MESHES_OK: return "renderMeshesOk";
        case CounterType::PRESENT_COUNT: return "present";
        case CounterType::SWAP_OK: return "swapOk";
        case CounterType::SWAP_FAIL: return "swapFail";
        case CounterType::BACKEND_INIT_SUCCESS: return "backendInitSuccess";
        case CounterType::BACKEND_INIT_FAIL: return "backendInitFail";
        case CounterType::RESOURCE_CREATE_SUCCESS: return "resourceCreateSuccess";
        case CounterType::RESOURCE_CREATE_FAIL: return "resourceCreateFail";
        case CounterType::RESOURCE_UPLOAD_SUCCESS: return "resourceUploadSuccess";
        case CounterType::RESOURCE_UPLOAD_FAIL: return "resourceUploadFail";
        case CounterType::RESOURCE_DESTROY_SUCCESS: return "resourceDestroySuccess";
        case CounterType::RESOURCE_DESTROY_FAIL: return "resourceDestroyFail";
        case CounterType::SHADER_COMPILE_SUCCESS: return "shaderCompileSuccess";
        case CounterType::SHADER_COMPILE_FAIL: return "shaderCompileFail";
        case CounterType::SHADER_LINK_SUCCESS: return "shaderLinkSuccess";
        case CounterType::SHADER_LINK_FAIL: return "shaderLinkFail";
        case CounterType::SDF_RENDER_SUCCESS: return "sdfRenderSuccess";
        case CounterType::SDF_RENDER_FAIL: return "sdfRenderFail";
        case CounterType::MESH_RENDER_SUCCESS: return "meshRenderSuccess";
        case CounterType::MESH_RENDER_FAIL: return "meshRenderFail";
        case CounterType::FRAME_BEGIN_COUNT: return "frameBegin";
        case CounterType::FRAME_END_COUNT: return "frameEnd";
        case CounterType::FRAME_ERROR_COUNT: return "frameError";
        case CounterType::WARNING_COUNT: return "warningCount";
        case CounterType::ERROR_COUNT: return "errorCount";
        case CounterType::FATAL_COUNT: return "fatalCount";
        default: return "unknown";
    }
}

// Thread-safe counter collection
class DiagnosticCounters {
public:
    DiagnosticCounters() {
        for (size_t i = 0; i < COUNTER_COUNT; ++i) {
            counters_[i].store(0);
        }
    }
    
    // Increment a counter (thread-safe)
    void Increment(CounterType type) {
        counters_[static_cast<size_t>(type)].fetch_add(1, std::memory_order_relaxed);
    }
    
    // Decrement a counter (thread-safe)
    void Decrement(CounterType type) {
        counters_[static_cast<size_t>(type)].fetch_sub(1, std::memory_order_relaxed);
    }
    
    // Add a value to a counter (thread-safe)
    void Add(CounterType type, int64_t value) {
        counters_[static_cast<size_t>(type)].fetch_add(value, std::memory_order_relaxed);
    }
    
    // Get counter value (thread-safe)
    int64_t Get(CounterType type) const {
        return counters_[static_cast<size_t>(type)].load(std::memory_order_relaxed);
    }
    
    // Set counter value (thread-safe)
    void Set(CounterType type, int64_t value) {
        counters_[static_cast<size_t>(type)].store(value, std::memory_order_relaxed);
    }
    
    // Reset all counters
    void Reset() {
        for (size_t i = 0; i < COUNTER_COUNT; ++i) {
            counters_[i].store(0, std::memory_order_relaxed);
        }
    }
    
    // Get all counters as a formatted string
    std::string ToFormattedString() const {
        std::string result;
        result.reserve(1024);
        
        // Existing counters (for compatibility with xr_diag_launch.cpp)
        result += "paint=" + std::to_string(Get(CounterType::PAINT_COUNT));
        result += " meshFrame=" + std::to_string(Get(CounterType::MESH_FRAME_COUNT));
        result += " activeTrue=" + std::to_string(Get(CounterType::ACTIVE_TRUE_COUNT));
        result += " activeFalse=" + std::to_string(Get(CounterType::ACTIVE_FALSE_COUNT));
        result += " renderMeshes=" + std::to_string(Get(CounterType::RENDER_MESHES_COUNT));
        result += " renderMeshesOk=" + std::to_string(Get(CounterType::RENDER_MESHES_OK));
        result += " present=" + std::to_string(Get(CounterType::PRESENT_COUNT));
        result += " swapOk=" + std::to_string(Get(CounterType::SWAP_OK));
        result += " swapFail=" + std::to_string(Get(CounterType::SWAP_FAIL));
        
        return result;
    }
    
    // Get all counters as a vector of pairs (name, value)
    std::vector<std::pair<std::string, int64_t>> GetAllCounters() const {
        std::vector<std::pair<std::string, int64_t>> result;
        result.reserve(COUNTER_COUNT);
        
        for (size_t i = 0; i < COUNTER_COUNT; ++i) {
            CounterType type = static_cast<CounterType>(i);
            result.emplace_back(
                CounterTypeToString(type),
                counters_[i].load(std::memory_order_relaxed)
            );
        }
        
        return result;
    }
    
    // Get error-related counters
    std::string GetErrorSummary() const {
        std::string result;
        result.reserve(256);
        
        int64_t errorCount = Get(CounterType::ERROR_COUNT);
        int64_t warningCount = Get(CounterType::WARNING_COUNT);
        int64_t fatalCount = Get(CounterType::FATAL_COUNT);
        
        result += "errors=" + std::to_string(errorCount);
        result += " warnings=" + std::to_string(warningCount);
        result += " fatals=" + std::to_string(fatalCount);
        
        return result;
    }

private:
    static constexpr size_t COUNTER_COUNT = 30; // Total number of counter types
    
    std::atomic<int64_t> counters_[COUNTER_COUNT];
};

// Global counter instance (singleton)
class DiagnosticCountersGlobal {
public:
    static DiagnosticCounters& GetInstance() {
        static DiagnosticCounters instance;
        return instance;
    }
};

// Convenience macros for incrementing counters
#define XR_DIAG_INC_COUNTER(type) \
    xraphics::diagnostics::DiagnosticCountersGlobal::GetInstance().Increment(type)

#define XR_DIAG_DEC_COUNTER(type) \
    xraphics::diagnostics::DiagnosticCountersGlobal::GetInstance().Decrement(type)

#define XR_DIAG_ADD_COUNTER(type, value) \
    xraphics::diagnostics::DiagnosticCountersGlobal::GetInstance().Add(type, value)

#define XR_DIAG_GET_COUNTER(type) \
    xraphics::diagnostics::DiagnosticCountersGlobal::GetInstance().Get(type)

} // namespace diagnostics
} // namespace xraphics