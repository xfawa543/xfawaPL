// sd_sphere.cl — Phase 1 OpenCL kernel: signed distance to sphere
// Input: float4 array (points), count, radius
// Output: float array (distance results)

__kernel void sd_sphere(
    __global const float4* points,
    __global float* results,
    float radius,
    int count
) {
    int i = get_global_id(0);
    if (i >= count) return;

    float3 p = points[i].xyz;
    float d = length(p) - radius;
    results[i] = d;
}

// sd_box.cl — Phase 2 OpenCL kernel: signed distance to box
// Input: float4 array (points), halfExtents, count
// Output: float array (distance results)

float sd_box_impl(float3 p, float3 b) {
    float3 q = fabs(p) - b;
    float outsideDist = length(max(q, (float3)(0.0f, 0.0f, 0.0f)));
    float insideDist = fmin(fmax(q.x, fmax(q.y, q.z)), 0.0f);
    return outsideDist + insideDist;
}

__kernel void sd_box(
    __global const float4* points,
    __global float* results,
    float4 halfExtents,
    int count
) {
    int i = get_global_id(0);
    if (i >= count) return;
    float3 p = points[i].xyz;
    float3 b = halfExtents.xyz;
    results[i] = sd_box_impl(p, b);
}

// --- Phase 3: sdPrimitive — generic SDF dispatcher ---
// Matches xfawa_winrt.cpp sdPrimitive() for sceneType 2-9

float sd_sphere_p(float3 p) { return length(p) - 0.8f; }
float sd_box_p(float3 p) {
    float3 q = fabs(p) - (float3)(0.6f, 0.6f, 0.6f);
    float outside = length(max(q, (float3)(0.0f, 0.0f, 0.0f)));
    float inside = fmin(fmax(q.x, fmax(q.y, q.z)), 0.0f);
    return outside + inside;
}
float sd_plane_p(float3 p) {
    const float t = 0.55f;
    float c = cos(t), s = sin(t);
    float3 tilted = (float3)(p.x, p.y*c - p.z*s, p.y*s + p.z*c);
    float3 q = fabs(tilted) - (float3)(1.4f, 0.04f, 1.4f);
    float outside = length(max(q, (float3)(0.0f, 0.0f, 0.0f)));
    float inside = fmin(fmax(q.x, fmax(q.y, q.z)), 0.0f);
    return outside + inside;
}
float sd_cylinder_p(float3 p) {
    float d = sqrt(p.x*p.x + p.z*p.z) - 0.5f;
    float cap = fabs(p.y) - 0.7f;
    float outside = fmax(d, cap);
    float inside = fmin(d, cap);
    return (outside < 0.0f) ? inside : outside;
}
float sd_capsule_p(float3 p) {
    float3 a = (float3)(0.0f, -0.6f, 0.0f);
    float3 b = (float3)(0.0f, 0.6f, 0.0f);
    float3 ab = b - a;
    float3 ap = p - a;
    float t = dot(ap, ab) / dot(ab, ab);
    t = fmax(0.0f, fmin(1.0f, t));
    float3 closest = a + ab * t;
    return length(p - closest) - 0.35f;
}
float sd_cone_p(float3 p) {
    float r = 0.7f, h = 1.0f;
    float3 q = (float3)(p.x, p.y + 0.5f, p.z);
    float qx = sqrt(q.x*q.x + q.z*q.z);
    float inv = 1.0f / sqrt(h*h + r*r);
    float d_slant = (h*qx + r*q.y - r*h) * inv;
    float d_base = -q.y;
    float d_apex = q.y - h;
    return fmax(d_slant, fmax(d_base, d_apex));
}
float sd_torus_p(float3 p) {
    float qx = sqrt(p.x*p.x + p.z*p.z) - 0.6f;
    return sqrt(qx*qx + p.y*p.y) - 0.25f;
}
float sd_mesh_p(float3 p) {
    float3 q = fabs(p) - (float3)(0.5f, 0.5f, 0.5f);
    float outside = length(max(q, (float3)(0.0f, 0.0f, 0.0f)));
    float inside = fmin(fmax(q.x, fmax(q.y, q.z)), 0.0f);
    return outside + inside;
}
__kernel void sd_primitive(
    __global const float4* points,
    __global float* results,
    __global const int* sceneTypes,
    int count
) {
    int i = get_global_id(0);
    if (i >= count) return;
    float3 p = points[i].xyz;
    int st = sceneTypes[i];
    float d;
    if (st == 2)       d = sd_box_p(p);
    else if (st == 3)  d = sd_sphere_p(p);
    else if (st == 4)  d = sd_plane_p(p);
    else if (st == 5)  d = sd_cylinder_p(p);
    else if (st == 6)  d = sd_capsule_p(p);
    else if (st == 7)  d = sd_cone_p(p);
    else if (st == 8)  d = sd_torus_p(p);
    else if (st == 9)  d = sd_mesh_p(p);
    else               d = 0.0f;
    results[i] = d;
}
