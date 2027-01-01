#pragma once
// OpenCLBackend.h — OpenCL Compute Backend (Phase 1)
// Compute-only: runs SDF kernels on GPU, delegates display to OpenGL.
// Phase 1: sdSphere kernel only.

#include "../IRenderBackend.h"
#include <vector>
#include <cstdint>

// Forward declare CL types to avoid requiring CL headers in the header
typedef struct _cl_device_id*    cl_device_id;
typedef struct _cl_context*      cl_context;
typedef struct _cl_command_queue* cl_command_queue;
typedef struct _cl_program*      cl_program;
typedef struct _cl_kernel*       cl_kernel;
typedef struct _cl_mem*          cl_mem;
typedef struct _cl_event*        cl_event;

class OpenCLBackend : public IRenderBackend {
public:
    OpenCLBackend() = default;
    ~OpenCLBackend() override { Shutdown(); }

    // IRenderBackend
    bool Init(XrWindowHandle window, const RenderConfig& config) override;
    void Shutdown() override;
    void BeginFrame() override;
    void Render(const RenderView& view, const std::vector<RenderObject>& objects) override;
    void EndFrame() override;
    void Present(XrSurfaceHandle surface, int destX, int destY, int destW, int destH) override;
    void OnResize(int width, int height) override;

    BackendType GetType() const override { return BackendType::OpenCL; }
    BackendCapabilities GetCapabilities() const override {
        BackendCapabilities c;
        c.supportsCompute = true;
        c.name = "OpenCL Compute";
        return c;
    }
    BackendMemory GetMemoryUsage() const override;
    BackendPerf GetPerformanceInfo() const override;

    const uint32_t* GetFramePixels() const override { return pixelBuffer_.data(); }
    int GetFrameWidth() const override { return renderW_; }
    int GetFrameHeight() const override { return renderH_; }
    bool IsReference() const override { return false; }
    int CompareWithReference(const IRenderBackend* ref) const override;

    // Set the display backend to delegate Present() to
    void SetDisplayBackend(IRenderBackend* display) { displayBackend_ = display; }

    // T2: run the existing FSR1 EASU(+RCAS) kernels on an externally-supplied
    // raster (e.g. the mesh path's internal-resolution pixels) and produce a
    // dstW x dstH output on the GPU. Reuses kernelEasu_/kernelRcas_ (no FSR
    // reimplementation). useRcas=true also applies the RCAS sharpen pass with
    // the given sharpness. easuMs/rcasMs (if non-null) receive the kernel
    // wall times. Returns false if OpenCL / the FSR kernels are unavailable.
    bool RunFSR(const uint32_t* src, int srcW, int srcH,
                int dstW, int dstH, bool useRcas, float rcasSharpness,
                double* easuMs, double* rcasMs);
    const uint32_t* GetFSROutput() const { return fsrOutput_.data(); }

private:
    RenderConfig config_ = {};
    int renderW_ = 0, renderH_ = 0;
    int internalW_ = 0, internalH_ = 0;
    float renderScale_ = 1.0f;
    std::vector<uint32_t> pixelBuffer_;

    // OpenCL objects
    cl_device_id     device_       = nullptr;
    cl_context       context_      = nullptr;
    cl_command_queue queue_        = nullptr;
    cl_program       program_      = nullptr;
    cl_kernel        kernelSphere_      = nullptr;
    cl_kernel        kernelBox_         = nullptr;
    cl_kernel        kernelPrimitive_   = nullptr;
    cl_kernel        kernelSceneMulti_  = nullptr;
    cl_kernel        kernelNormal_      = nullptr;
    cl_kernel        kernelShadow_      = nullptr;
    cl_kernel        kernelLighting_    = nullptr;
    cl_kernel        kernelRender_      = nullptr;
    cl_kernel        kernelEasu_     = nullptr;
    cl_kernel        kernelRcas_     = nullptr;
    cl_mem           objBuffer_   = nullptr;
    cl_mem           pixelBufferCL_ = nullptr;
    cl_mem           outputBufferCL_ = nullptr;
    cl_mem           rcasBufferCL_ = nullptr;
    cl_event         readEvent_   = nullptr;
    int              objBufferCapacity_ = 0;
    float            lastSceneRadius_ = 10.0f;
    cl_mem           fsrSrcCL_        = nullptr;  // T2 mesh-FSR input scratch buffer
    int              fsrSrcCapacity_  = 0;
    size_t           fsrDstBytes_     = 0;        // current outputBufferCL_ byte size
    size_t           fsrRcasBytes_    = 0;        // current rcasBufferCL_ byte size
    std::vector<uint32_t> fsrOutput_;             // T2 mesh-FSR result (dstW x dstH)

    // Display backend (OpenGL)
    IRenderBackend* displayBackend_ = nullptr;

    BackendPerf perf_;
    int objCount_ = 0;
    bool sdSphereTested_     = false;
    bool sdBoxTested_        = false;
    bool sdPrimitiveTested_  = false;
    bool sdSceneMultiTested_ = false;
    bool sdNormalTested_     = false;
    bool sdShadowTested_     = false;
    bool sdLightingTested_   = false;
    bool sdRenderTested_     = false;

    bool InitCL();
    bool BuildKernels();
    void CleanupCL();
    void ResizeBuffers(int w, int h);
    void UploadObjects(const std::vector<RenderObject>& objects);
};
