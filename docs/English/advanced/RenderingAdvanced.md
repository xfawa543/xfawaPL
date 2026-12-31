# 3D Rendering Advanced

This document covers scene composition, the lighting model, camera control and the rendering pipeline of the 3D renderer.

---

## Scene Composition

All `x3d` objects share the same world coordinate system and are placed by their `position`, composing a unified 3D scene.

### Smooth Union Blending

Overlapping objects are merged with **smooth-union**, blend factor `k=0.15`:

```
d = smoothUnion(d1, d2, 0.15)
```

You don't need to worry about z-fighting — overlapping regions are naturally "welded" into a single shape. This is great for building combined models:

```xfawa
class Snowman {
    body = x3d.sphere(
        position=(0, 1.0, 0)
        size=(2.0, 2.0, 2.0)
        color=#FFFFFF
    )
    head = x3d.sphere(
        position=(0, 2.6, 0)
        size=(1.2, 1.2, 1.2)
        color=#FFFFFF
    )
}
```

### Stacking Shapes into Towers

Different primitives can be stacked along the Y axis into a tower. Adjacent layers automatically produce a soft contact shadow:

```xfawa
class Tower {
    layer1 = x3d.box(
        position=(0, 0.5, 0)
        size=(2.0, 0.8, 2.0)
        color=#FF6644
    )
    layer2 = x3d.cylinder(
        position=(0, 1.5, 0)
        size=(1.2, 0.6, 1.2)
        color=#44BBFF
    )
    layer3 = x3d.sphere(
        position=(0, 2.8, 0)
        size=(1.0, 1.0, 1.0)
        color=#44FF88
    )
}
```

> Note: overlapping regions are the smooth-union blend band, where the normal is influenced by both shapes. Ambient occlusion (AO) is stronger there and the color looks darker — this is correct contact shadowing, not a rendering bug.

---

## Lighting Model

Each hit pixel is shaded with the following formula:

```
lighting = 0.25 + diffuse * 0.95 * shadow
color    = albedo * lighting * ao + spec * 0.35 + rim
```

| Component | Description |
|-----------|-------------|
| Sky light | Fixed direction `ld = (0.577, 0.577, 0.577)` (normalized (1,1,1)), provides a minimum ambient brightness of 0.25 |
| Diffuse | `max(0, dot(n, ld))`, varies with the angle between the surface normal and the light |
| Soft shadow | SDF shadow marching, up to 12 steps, softness k=8, returns 0..1 |
| Ambient occlusion | Probes 4 points along the normal (h=0.01..0.37), darkens crevices and contact areas |
| Specular | `pow(max(0, dot(n, halfDir)), 4) * 0.35`, where halfDir is the half vector between view and light |
| Rim light | `pow(1 - max(0, dot(n, -rd)), 2) * 0.25`, a silhouette edge highlight |

So surfaces facing the sky are brighter, surfaces in shadows or in contact bands (strong AO) are darker, and edges pick up specular and rim highlights.

---

## Camera Control

The camera is created with `x3d.camera`. There is one active camera; `yaw`, `pitch` and `fov` are all in degrees:

```xfawa
camera = x3d.camera(
    position=(0, 3, 7)
    yaw=0
    pitch=5
    fov=65
)
```

Control it in real time inside a `loop`:

```xfawa
loop {
    speed = 0.08
    if keyboard.w { camera.move.forward(speed) }
    if keyboard.s { camera.move.backward(speed) }
    if keyboard.a { camera.move.left(speed) }
    if keyboard.d { camera.move.right(speed) }
    if keyboard.space { camera.move.up(speed) }
    if keyboard.ctrl { camera.move.down(speed) }
    camera.look(yaw=mouse.dx, pitch=mouse.dy)
}
```

| Method | Description |
|--------|-------------|
| `camera.move.forward/backward/left/right/up/down(d)` | Move `d` units in the given direction |
| `camera.look(yaw, pitch)` | Accumulative view rotation (deltas); pitch is clamped to -89..89 degrees |

---

## Rendering Pipeline and Backends

3D rendering uses **SDF ray marching**, split into three stages:

```
Scene objects --> Compute backend --> Pixel buffer --> Display backend
                       |
               OpenCL (GPU, preferred)
               CPU reference (fallback)
```

| Backend | Type | Description |
|---------|------|-------------|
| OpenCL | Compute | GPU-parallel ray marching, one work-item per pixel, fastest |
| CPU | Compute | Reference implementation, automatic fallback if OpenCL init fails |
| OpenGL | Display | Uploads the pixel buffer as a texture and draws a fullscreen quad |

On startup the renderer runs a **consistency self-test** comparing GPU output against the CPU reference:

- sdSphere / sdBox / sdPrimitive (primitive distance fields)
- sdSceneMulti (multi-object scene distance field)
- sdNormal (tetrahedron normal)
- sdShadow / sdLighting / sdRender (full-frame render)

Only a fully passing suite confirms the backend is correct; any mismatch prints FAIL to the console.

---

## Performance and Tuning

| Technique | Description |
|-----------|-------------|
| Internal resolution `renderScale < 1` | Render at a lower resolution, then upscale with FSR-style EASU/RCAS sharpening — greatly reduces workload |
| Ray marching budget | Up to 48 steps, hit epsilon 0.002 |
| Object count | Fewer objects means faster marching; smooth-union merged shapes reduce occlusion work |
| Normal step | Tetrahedron normal uses finite-difference step h=0.003, affects surface normal accuracy only |

---

## Complete Example: Primitive Tower

```xfawa
#primitive_tower {
    fn main() {
        window {
            width: 800
            height: 600
            title: "Primitive Tower"

            class Tower {
                camera = x3d.camera(
                    position=(0, 3, 7)
                    yaw=0
                    pitch=5
                    fov=65
                )

                base = x3d.plane(
                    position=(0, -0.5, 0)
                    size=(6, 1, 6)
                    color=#223344
                )

                layer1 = x3d.box(
                    position=(0, 0.5, 0)
                    size=(2.0, 0.8, 2.0)
                    color=#FF6644
                )

                layer2 = x3d.cylinder(
                    position=(0, 1.5, 0)
                    size=(1.2, 0.6, 1.2)
                    color=#44BBFF
                )

                layer3 = x3d.sphere(
                    position=(0, 2.8, 0)
                    size=(1.0, 1.0, 1.0)
                    color=#44FF88
                )

                layer4 = x3d.torus(
                    position=(0, 4.0, 0)
                    size=(0.8, 0.15, 0.8)
                    color=#FFCC44
                    rotation=30
                )

                top = x3d.capsule(
                    position=(0, 5.2, 0)
                    size=(0.3, 1.0, 0.3)
                    color=#FF44AA
                )

                flag = x3d.cone(
                    position=(0, 6.5, 0)
                    size=(0.5, 0.8, 0.5)
                    color=#FF4444
                )
            }

            text {
                x: 10
                y: 10
                width: 780
                height: 20
                text: "Primitive Tower - WASD Move | All 7 SDF types stacked"
            }

            loop {
                speed = 0.08
                if keyboard.w { camera.move.forward(speed) }
                if keyboard.s { camera.move.backward(speed) }
                if keyboard.a { camera.move.left(speed) }
                if keyboard.d { camera.move.right(speed) }
                if keyboard.space { camera.move.up(speed) }
                if keyboard.ctrl { camera.move.down(speed) }
                camera.look(yaw=mouse.dx, pitch=mouse.dy)
            }
        }
    }
}
```

---

## Related Documents

- [Window System (x3d 3D rendering)](../WindowSystem.md)
- [Window System Advanced Usage](./WindowSystemAdvanced.md)
- [Built-in Functions Advanced](./BuiltinsAdvanced.md)
