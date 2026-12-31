# Window System

This document introduces the xfawaPL window system (Xraphics).

---

## window Statement

Create native window applications.

### Syntax

```xfawa
window {
    width: <width>
    height: <height>
    title: "<title>"
    color: <color>
}
```

### Window Properties

| Property | Type | Description | Example |
|------|------|------|------|
| `width` | int | Window width | `width: 400` |
| `height` / `high` | int | Window height | `height: 300` |
| `title` | string | Window title | `title: "My App"` |
| `color` | string | Window background color | `color: red` |
| `style` | string | Window style | `style: modern` |

### Supported Colors

| Color Name | Description |
|--------|------|
| `red` | Red |
| `green` | Green |
| `blue` | Blue |
| `white` | White |
| `black` | Black |
| `yellow` | Yellow |
| `cyan` | Cyan |
| `lightblue` | Light blue |
| `lightgreen` | Light green |

### Example

```xfawa
#simple_window {
    fn main() {
        window {
            width: 420
            height: 260
            title: "Simple Window"
            color: white
        }
    }
}
```

---

## text Component

Add text display to window.

### Syntax

```xfawa
text {
    x: <X coordinate>
    y: <Y coordinate>
    width: <width>
    height: <height>
    text: "<text content>"
}
```

### Properties

| Property | Type | Description |
|------|------|------|
| `x` | int | X coordinate |
| `y` | int | Y coordinate |
| `width` | int | Text area width |
| `height` | int | Text area height |
| `text` | string | Text to display |

### Example

```xfawa
#text_demo {
    fn main() {
        window {
            width: 400
            height: 200
            title: "Text Demo"
            
            text {
                x: 100
                y: 50
                width: 200
                height: 30
                text: "Hello, xfawaPL!"
            }
        }
    }
}
```

---

## button Component

Add button to window.

### Syntax

```xfawa
button {
    x: <X coordinate>
    y: <Y coordinate>
    width: <width>
    height: <height>
    text: "<button text>"
    
    // Code to execute when button is clicked
    <code>
}
```

### Properties

| Property | Type | Description |
|------|------|------|
| `x` | int | X coordinate |
| `y` | int | Y coordinate |
| `width` | int | Button width |
| `height` / `high` | int | Button height |
| `text` / `title` | string | Button text |

### Example

```xfawa
#button_demo {
    fn main() {
        window {
            width: 400
            height: 200
            title: "Button Demo"
            
            button {
                x: 100
                y: 80
                width: 200
                height: 40
                text: "Click Me"

                print("Button clicked!")
            }
        }
    }
}
```

---

## XSS Style System

Use XSS (xfawa Style Sheets) files to define component styles.

### Syntax

Specify style file in window:

```xfawa
window {
    width: 600
    height: 400
    title: "Styled Window"
    color: white
    style: "styles.xss"

    // components...
}
```

### XSS File Format

```css
button {
    background-color: #2d7ff9
    text-color: white
    border-radius: 8
    border-width: 1
    border-color: #1d4fa0
}
```

### Style Properties

| Property | Type | Description |
|------|------|------|
| `background-color` | color | Background color (hexadecimal) |
| `text-color` | color | Text color |
| `border-radius` | int | Border radius |
| `border-width` | int | Border width |
| `border-color` | color | Border color |

---

## Animation System

Define component animation effects in XSS files.

### Animation Parameters

| Parameter | Description | Example |
|------|------|------|
| `x-animation` | X-axis movement animation | `x-animation: animation(10, 200)` |
| `y-animation` | Y-axis movement animation | `y-animation: animation(50, 150)` |
| `width-animation` | Width change animation | `width-animation: animation(100, 300)` |
| `height-animation` | Height change animation | `height-animation: animation(40, 80)` |

### Animation Syntax

```css
animation(initial_value, target_value)
```

- **initial_value**: Value at animation start (pixels)
- **target_value**: Value at animation end (pixels)

### Animation Triggers

Use `animation-trigger {}` sub-block to define animation trigger conditions. Only animation parameters defined inside the trigger block will be controlled by the trigger.

#### Trigger Syntax

```css
button {
    // style properties...

    animation-trigger {
        // animation parameters (inside trigger block)
        x-animation: animation(10, 200)
        y-animation: animation(50, 150)
        width-animation: animation(100, 300)
        height-animation: animation(40, 80)

        // trigger conditions
        window-click()           // full window click trigger
        window-click(x, y, w, h) // specific area click trigger
        key-click: "A"           // key press trigger
        button-click: "namespace" // button namespace trigger
    }
}
```

#### Trigger Condition Types

| Trigger | Syntax | Description |
|--------|------|------|
| **window-click** | `window-click()` | Trigger on click anywhere in window |
| **window-click** | `window-click(x, y, w, h)` | Trigger on click in specific area (x, y is top-left corner, w, h is area width and height) |
| **key-click** | `key-click: "key_name"` | Trigger on key press (supports A-Z letter keys) |
| **button-click** | `button-click: "namespace"` | Trigger on click of button with specified namespace |

### Animation Examples

#### Example 1: Window Click Trigger

```xfawa
#window_click_demo {
    fn main() {
        window {
            width: 600
            height: 400
            title: "Window Click Animation"
            color: white
            style: "animation.xss"

            text {
                x: 10
                y: 10
                text: "Click anywhere to trigger animation"
            }

            button {
                x: 10
                y: 100
                width: 120
                height: 40
                text: "Animated Button"
                print("Button clicked")
            }
        }
    }
}
```

**animation.xss:**

```css
button {
    background-color: #2d7ff9
    text-color: white
    border-radius: 8
    border-width: 1
    border-color: #1d4fa0

    animation-trigger {
        x-animation: animation(10, 400)
        y-animation: animation(100, 100)
        width-animation: animation(120, 200)
        height-animation: animation(40, 80)
        window-click()
    }
}
```

#### Example 2: Key Click Trigger

```xfawa
#key_click_demo {
    fn main() {
        window {
            width: 600
            height: 400
            title: "Key Click Animation"
            color: white
            style: "key_animation.xss"

            text {
                x: 10
                y: 10
                text: "Press 'A' key to trigger animation"
            }

            button {
                x: 10
                y: 100
                width: 120
                height: 40
                text: "Animated Button"
                print("Button clicked")
            }
        }
    }
}
```

**key_animation.xss:**

```css
button {
    background-color: #f92d7f
    text-color: white
    border-radius: 8
    border-width: 1
    border-color: #a01d4f

    animation-trigger {
        x-animation: animation(10, 400)
        y-animation: animation(100, 100)
        width-animation: animation(120, 200)
        height-animation: animation(40, 80)
        key-click: "A"
    }
}
```

### Animation Behavior Notes

1. **Auto-play Control**: Animation parameters inside `animation-trigger {}` block won't auto-play on program startup
2. **Trigger Activation**: Animation only activates and starts executing when trigger condition is met
3. **Animation Order**: Multiple animation parameters execute simultaneously, linearly interpolating from initial value to target value
4. **Unit**: All animation values are in pixels

---

## box Component

Add updatable text box to window, supports scrolling.

### Syntax

```xfawa
box {
    id: <identifier>
    x: <X coordinate>
    y: <Y coordinate>
    width: <width>
    height: <height>
    text: "<initial text>"
}
```

### Properties

| Property | Type | Description |
|------|------|------|
| `id` | string | Unique identifier for box |
| `x` | int | X coordinate |
| `y` | int | Y coordinate |
| `width` | int | Box width |
| `height` | int | Box height |
| `text` | string | Initial text content |

### Update box Content

Use `print` function to update box content:

```xfawa
print("new content", box_id)
```

### Scroll Feature

When box content exceeds visible area, use mouse wheel to scroll up and down.

### Example

```xfawa
#box_demo {
    fn main() {
        window {
            width: 500
            height: 400
            title: "Box Demo"
            
            box {
                id: output
                x: 50
                y: 50
                width: 400
                height: 250
                text: "Output will appear here..."
            }
            
            button {
                x: 150
                y: 320
                width: 200
                height: 40
                text: "Add Content"
                
                int num = rnd(1, 100)
                print(num, output)
            }
        }
    }
}
```

---

## class Model Collections

Define 3D/2D graphic model collections inside a `window` block.

### Syntax

```xfawa
class <name> {
    <object_name> = <preset>(params...)
}
```

### Constraints

- `class` can only be defined inside `window` sub-blocks (except .xfw library files)
- All graphic objects inside a `class` block are automatically rendered to the window

### Color Literals

Supports `#RGB` (3-digit) and `#RRGGBB` (6-digit) color literals:

```xfawa
color=#FF8800    // orange
color=#00FF00    // green
```

### Tuple Expressions

Use `(x, y, z)` form to pass position, size, and other parameters:

```xfawa
position = (100, 50, 0)
size = (200, 100)
```

---

## x3d Objects (3D Rendering)

3D primitive objects. All `x3d` objects share a unified 3D scene, rendered with **SDF (Signed Distance Field) ray marching**:

- **Compute backend**: OpenCL-accelerated (GPU-parallel ray marching) when available; falls back to the CPU reference backend automatically if OpenCL initialization fails.
- **Display backend**: OpenGL texture upload + fullscreen quad.
- **Consistency self-test**: on startup the renderer compares GPU output against the CPU reference (sphere/box/primitive distance, scene distance, normals, shadows, lighting, full-frame render) to guarantee both backends agree.

### Preset List

| Preset | Description | Main Parameters |
|--------|-------------|-----------------|
| `x3d.box` | Cuboid | position, size, color, rotation |
| `x3d.sphere` | Sphere | position, size, color, rotation |
| `x3d.plane` | Plane | position, size, color, rotation |
| `x3d.cylinder` | Cylinder | position, size, color, rotation |
| `x3d.capsule` | Capsule | position, size, color, rotation |
| `x3d.cone` | Cone | position, size, color, rotation |
| `x3d.torus` | Torus | position, size, color, rotation |
| `x3d.mesh` | Mesh model | position, size, color, rotation |
| `x3d.camera` | Camera (non-renderable) | position, yaw, pitch, fov |

### Parameters

| Parameter | Type | Description |
|-----------|------|-------------|
| `position` | tuple | 3D world coordinates (x, y, z) |
| `size` | tuple | Size (sx, sy, sz) |
| `color` | color | Color (#RRGGBB) |
| `rotation` | float | Rotation angle (degrees, auto-converted to radians) |

### Rendering Features

- **Unified scene**: all `x3d` objects live in the same world coordinate system and are placed by their `position`, composing one scene.
- **Smooth union blending**: overlapping objects are merged with smooth-union (blend factor k=0.15), enabling combined shapes such as snowmen or towers.
- **Lighting model**: sky light (normalized (1,1,1) direction) + diffuse + soft shadows (SDF shadow marching) + ambient occlusion (AO) + specular highlight + rim light.
- **Adaptive stepping**: ray marching up to 48 steps, hit epsilon 0.002.
- **Internal resolution**: supports `renderScale < 1` for low-resolution internal rendering, upscaled to the target resolution with FSR-style EASU/RCAS sharpening.

### Camera

The camera is created with `x3d.camera` and is a non-renderable object:

| Parameter | Description |
|-----------|-------------|
| `position` | World coordinates (x, y, z) |
| `yaw` | Horizontal heading (degrees) |
| `pitch` | Vertical angle (degrees, clamped to -89..89) |
| `fov` | Field of view (degrees) |

You can control the camera in real time inside a `loop`:

```xfawa
loop {
    if keyboard.w { camera.move.forward(0.1) }
    if keyboard.s { camera.move.backward(0.1) }
    if keyboard.a { camera.move.left(0.1) }
    if keyboard.d { camera.move.right(0.1) }
    if keyboard.space { camera.move.up(0.1) }
    if keyboard.shift { camera.move.down(0.1) }
    camera.look(yaw=mouse.dx, pitch=mouse.dy)
}
```

### Example

```xfawa
class Scene3D {
    box_obj = x3d.box(
        position=(0, 0, 0)
        size=(2, 2, 2)
        color=#FF8800
    )
    sphere_obj = x3d.sphere(
        position=(3, 0, 0)
        size=(2, 2, 2)
        color=#00FF00
    )
}
```

> For more on scene composition, lighting model and the rendering pipeline, see [3D Rendering Advanced](./advanced/RenderingAdvanced.md).

---

## x2d Objects (2D Rendering)

2D primitive objects.

### Preset List

| Preset | Description |
|--------|-------------|
| `x2d.line` | Line |
| `x2d.rect` | Rectangle |
| `x2d.roundRect` | Rounded rectangle |
| `x2d.circle` | Circle |
| `x2d.ellipse` | Ellipse |
| `x2d.arc` | Arc |
| `x2d.polygon` | Polygon |
| `x2d.image` | Image |
| `x2d.text` | Text |

---

## loop Game Loop

Define a `loop` block inside a `window` block. Statements inside are executed every frame via WM_TIMER callback.

### Syntax

```xfawa
loop {
    <statements executed every frame>
}
```

### Example

```xfawa
loop {
    if keyboard.w {
        camera.move.forward(0.1)
    }
    camera.look(yaw=mouse.dx, pitch=mouse.dy)
}
```

---

## Related Documents

- [3D Rendering Advanced](./advanced/RenderingAdvanced.md)
- [Window System Advanced Usage](./advanced/WindowSystemAdvanced.md)
- [Built-in Functions](./Builtins.md)
- [Basic Syntax](./BasicSyntax.md)
