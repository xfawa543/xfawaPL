// xr_camera.cpp — platform-neutral camera state and API (S6.1).
// Bodies moved verbatim from xfawa_winrt.cpp; names, parameters, behavior and
// the xr_camera_* C ABI are unchanged. g_camera has its single definition here.

#include "xr_camera.h"
#include <cmath>

// The single camera instance (extern-declared in xr_camera.h).
XRCamera g_camera;

extern "C" void xr_camera_create(float posX, float posY, float posZ, float yaw, float pitch, float fov) {
    g_camera.posX = posX;
    g_camera.posY = posY;
    g_camera.posZ = posZ;
    g_camera.yaw = yaw;
    g_camera.pitch = pitch;
    g_camera.fov = fov;
    g_camera.active = true;
}

// Camera move: direction 0=forward, 1=backward, 2=left, 3=right, 4=up, 5=down
// Movement is relative to camera yaw (not world coords)
extern "C" void xr_camera_move(int direction, float distance) {
    float yawRad = g_camera.yaw * 3.14159265f / 180.0f;
    // Forward direction (in XZ plane): (-sin(yaw), 0, -cos(yaw))
    // yaw=180 => forward = (0, 0, -1) i.e. towards -Z (default view direction)
    float fwdX = -sinf(yawRad);
    float fwdZ = -cosf(yawRad);
    // Right direction (perpendicular to forward): (cos(yaw), 0, -sin(yaw))
    float rightX = cosf(yawRad);
    float rightZ = -sinf(yawRad);

    switch (direction) {
        case 0: g_camera.posX += fwdX * distance; g_camera.posZ += fwdZ * distance; break;
        case 1: g_camera.posX -= fwdX * distance; g_camera.posZ -= fwdZ * distance; break;
        case 2: g_camera.posX -= rightX * distance; g_camera.posZ -= rightZ * distance; break;
        case 3: g_camera.posX += rightX * distance; g_camera.posZ += rightZ * distance; break;
        case 4: g_camera.posY += distance; break;
        case 5: g_camera.posY -= distance; break;
    }
}

// Camera look: adjust yaw and pitch by deltas (degrees)
// Mouse right => deltaYaw > 0 => turn the view right (yaw decreases in the
// standard convention where forward = (-sin yaw, sin pitch, -cos yaw)).
// Mouse down  => deltaPitch > 0 => look down.
extern "C" void xr_camera_look(float deltaYaw, float deltaPitch) {
    g_camera.yaw -= deltaYaw;
    g_camera.pitch -= deltaPitch;
    // Clamp pitch to avoid gimbal lock
    if (g_camera.pitch > 89.0f) g_camera.pitch = 89.0f;
    if (g_camera.pitch < -89.0f) g_camera.pitch = -89.0f;
}

// Camera property getters
extern "C" float xr_camera_get_pos_x() { return g_camera.posX; }
extern "C" float xr_camera_get_pos_y() { return g_camera.posY; }
extern "C" float xr_camera_get_pos_z() { return g_camera.posZ; }
extern "C" float xr_camera_get_yaw() { return g_camera.yaw; }
extern "C" float xr_camera_get_pitch() { return g_camera.pitch; }
extern "C" float xr_camera_get_fov() { return g_camera.fov; }

// Camera property setters (for camera.position = ..., camera.yaw = ..., etc.)
extern "C" void xr_camera_set_pos(float x, float y, float z) {
    g_camera.posX = x; g_camera.posY = y; g_camera.posZ = z;
}
extern "C" void xr_camera_set_yaw(float v) { g_camera.yaw = v; }
extern "C" void xr_camera_set_pitch(float v) { g_camera.pitch = v; }
extern "C" void xr_camera_set_fov(float v) { g_camera.fov = v; }
