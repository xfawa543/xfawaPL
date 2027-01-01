#pragma once
// xr_camera.h — platform-neutral camera state and API (S6.1).
// Moved verbatim from xfawa_winrt.cpp: single active camera per window.
// No platform or graphics-API dependencies. The camera state is shared with
// the runtime composition (xfawa_winrt.cpp) through the single definition in
// xr_camera.cpp; symbol names and the xr_camera_* C ABI are unchanged.

#ifdef __cplusplus
extern "C" {
#endif

// Camera state (single active camera per window)
struct XRCamera {
    float posX = 0.0f, posY = 1.6f, posZ = 5.0f;
    float yaw = 180.0f;    // degrees (horizontal rotation)
    float pitch = 0.0f;    // degrees (vertical rotation)
    float fov = 75.0f;     // degrees
    bool active = false;
};

// The single camera instance (defined once in xr_camera.cpp).
extern XRCamera g_camera;

// Create/activate the camera with explicit parameters.
void xr_camera_create(float posX, float posY, float posZ, float yaw, float pitch, float fov);
// Move relative to camera yaw. direction 0=forward, 1=backward, 2=left,
// 3=right, 4=up, 5=down.
void xr_camera_move(int direction, float distance);
// Adjust yaw/pitch by deltas (degrees), pitch clamped to [-89, 89].
void xr_camera_look(float deltaYaw, float deltaPitch);
// Property getters.
float xr_camera_get_pos_x();
float xr_camera_get_pos_y();
float xr_camera_get_pos_z();
float xr_camera_get_yaw();
float xr_camera_get_pitch();
float xr_camera_get_fov();
// Property setters.
void xr_camera_set_pos(float x, float y, float z);
void xr_camera_set_yaw(float v);
void xr_camera_set_pitch(float v);
void xr_camera_set_fov(float v);

#ifdef __cplusplus
}
#endif
