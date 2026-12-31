#pragma once
#include "../math/Vec3.h"
#include <cstdint>
#include <vector>

enum class RenderObjectType {
    Box = 0,
    Sphere = 1,
    Plane = 2,
    Cylinder = 3,
    Capsule = 4,
    Cone = 5,
    Torus = 6,
    Mesh = 7,
    Camera = 99,
    MultiScene = 10
};

struct RenderObject {
    int type;
    Vec3 position;
    Vec3 size;
    uint32_t color;
    float rotation;
    float boundRadius;
};

struct RenderCamera {
    Vec3 position;
    float yaw;
    float pitch;
    float fov;
};

struct RenderScene {
    std::vector<RenderObject> objects;
    RenderCamera camera;
    int width;
    int height;
};
