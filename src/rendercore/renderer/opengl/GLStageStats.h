#pragma once
// GLStageStats.h — GL stage timing breakdown shared by the OpenGL platform
// surface (XrGLSurface) and the private GL renderer (OpenGLBackend).
// S5: moved verbatim from OpenGLBackend.h so both layers can accumulate into
// one structure without a header cycle. Pure measurement data; no algorithms.

struct GLStageStats {
    double gpuTotalMs = 0; // Total GPU time measured via GL timer query
    double meshUploadMs = 0;    // VBO/IBO glBufferData uploads (DrawMeshesInternal)
    double meshDrawMs = 0;      // glDrawElements loop
    double meshReadbackMs = 0;  // glReadPixels (pipeline sync) + vertical flip copy
    double presentUploadMs = 0; // full-frame texture upload (Present)
    double presentQuadMs = 0;   // fullscreen quad draw (glBegin/glEnd) only
    double presentFlushMs = 0;  // glFlush only
    double presentSwapMs = 0;   // SwapBuffers wall time only
    double presentClearMs = 0;  // glClear (empty-frame microbench) only
    double presentDrawMs = 0;   // fullscreen quad + glFlush + SwapBuffers
    double aaPassMs = 0;        // T6: AA present passes (FXAA / SMAA only)
    double xaaGpuMs = 0;        // T6: XAA pass1 GPU time (GL_TIME_ELAPSED, profile-gated)
    double resolveMs = 0;       // T6: MSAA blit-resolve (MeshFBO → resolveFBO)
    double pboMapWaitMs = 0;    // glMapBuffer stall waiting for readback data (GetMeshPixels)
    // --- NEW detailed timings (profile-gated only) ---
    double scenePrepMs = 0;           // BuildMeshCamera()
    double cullMs = 0;                // MeshPath::Cull()
    double glStateMs = 0;             // GL state ops in DrawMeshesInternal (excluding upload/draw/readback)
    double presentStateMs = 0;        // GL state ops in Present (excluding upload/quad/flush/swap)
    double presentUploadPrepMs = 0;   // texture bind / param before image upload
    double presentTexImageMs = 0;     // glTexImage2D path (allocation)
    double presentTexUploadMs = 0;    // glTexSubImage2D path (update)
    double pboMapMs = 0;              // glMapBuffer inside GetMeshPixels
    double pboUnmapMs = 0;            // glUnmapBuffer inside GetMeshPixels
    double pboCpuMs = 0;              // sum of map+copy+unmap
    double pixelCopyMs = 0;           // memcpy/Y-flip conversion in GetMeshPixels
    double flushGapMs = 0;            // gap between glFlush() return and SwapBuffers()
    double glBindFramebufferMs = 0;
    double glViewportMs = 0;
    double glScissorMs = 0;
    double glClearMs = 0;
    double glEnableDisableMs = 0;
    double glClientStateMs = 0;
    double presentTextureStateMs = 0;
    double presentProgramStateMs = 0;
    double presentMiscStateMs = 0;
    // New detailed timings for the SwapBuffers interval
    double preSwapMs = 0;          // gap after glFlush, before SwapBuffers call
    double swapCallMs = 0;          // time spent inside SwapBuffers()
    double postSwapMs = 0;          // any work after SwapBuffers returns
    // Additional fine-grained gaps (not part of the original stages)
    double meshToPresentGapMs = 0;   // time from end of DrawMeshesInternal to start of Present
    double presentGapMs = 0;         // gap inside Present (after glFlush, before SwapBuffers)
    double endFrameOverheadMs = 0;  // WM_PAINT bookkeeping / printf etc.

    long long uploads = 0;      // number of mesh VBO/IBO pairs uploaded this frame
    long long readbacks = 0;    // glReadPixels calls this frame
    void reset() { *this = GLStageStats(); }
};
