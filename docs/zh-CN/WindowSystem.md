# 窗口系统 (Window System)

本文档介绍 xfawaPL 的窗口系统 (Xraphics)。

---

## window 语句

创建原生窗口应用程序。

### 语法

```xfawa
window {
    width: <宽度>
    height: <高度>
    title: "<标题>"
    color: <颜色>
}
```

### 窗口属性

| 属性 | 类型 | 说明 | 示例 |
|------|------|------|------|
| `width` | int | 窗口宽度 | `width: 400` |
| `height` / `high` | int | 窗口高度 | `height: 300` |
| `title` | string | 窗口标题 | `title: "My App"` |
| `color` | string | 窗口背景颜色 | `color: red` |
| `style` | string | 窗口样式 | `style: modern` |

### 支持的颜色

| 颜色名 | 说明 |
|--------|------|
| `red` | 红色 |
| `green` | 绿色 |
| `blue` | 蓝色 |
| `white` | 白色 |
| `black` | 黑色 |
| `yellow` | 黄色 |
| `cyan` | 青色 |
| `lightblue` | 浅蓝色 |
| `lightgreen` | 浅绿色 |

### 示例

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

## text 组件

在窗口中添加文本显示。

### 语法

```xfawa
text {
    x: <X坐标>
    y: <Y坐标>
    width: <宽度>
    height: <高度>
    text: "<文本内容>"
}
```

### 属性

| 属性 | 类型 | 说明 |
|------|------|------|
| `x` | int | X坐标 |
| `y` | int | Y坐标 |
| `width` | int | 文本区域宽度 |
| `height` | int | 文本区域高度 |
| `text` | string | 显示的文本 |

### 示例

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

## button 组件

在窗口中添加按钮。

### 语法

```xfawa
button {
    x: <X坐标>
    y: <Y坐标>
    width: <宽度>
    height: <高度>
    text: "<按钮文本>"

    // 按钮点击时执行的代码
    <代码>
}
```

### 属性

| 属性 | 类型 | 说明 |
|------|------|------|
| `x` | int | X坐标 |
| `y` | int | Y坐标 |
| `width` | int | 按钮宽度 |
| `height` / `high` | int | 按钮高度 |
| `text` / `title` | string | 按钮文本 |

### 示例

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

## XSS 样式系统

使用 XSS (xfawa Style Sheets) 文件定义组件样式。

### 语法

在 window 中指定样式文件：

```xfawa
window {
    width: 600
    height: 400
    title: "Styled Window"
    color: white
    style: "styles.xss"

    // 组件...
}
```

### XSS 文件格式

```css
button {
    background-color: #2d7ff9
    text-color: white
    border-radius: 8
    border-width: 1
    border-color: #1d4fa0
}
```

### 样式属性

| 属性 | 类型 | 说明 |
|------|------|------|
| `background-color` | color | 背景颜色（十六进制） |
| `text-color` | color | 文本颜色 |
| `border-radius` | int | 圆角半径 |
| `border-width` | int | 边框宽度 |
| `border-color` | color | 边框颜色 |

---

## 动画系统

在 XSS 文件中定义组件动画效果。

### 动画参数

| 参数 | 说明 | 示例 |
|------|------|------|
| `x-animation` | X轴移动动画 | `x-animation: animation(10, 200)` |
| `y-animation` | Y轴移动动画 | `y-animation: animation(50, 150)` |
| `width-animation` | 宽度变化动画 | `width-animation: animation(100, 300)` |
| `height-animation` | 高度变化动画 | `height-animation: animation(40, 80)` |

### 动画语法

```css
animation(初始值, 目标值)
```

- **初始值**：动画开始时的值（像素）
- **目标值**：动画结束时的值（像素）

### 动画触发器

使用 `animation-trigger {}` 子块定义动画触发条件。只有在触发器块内定义的动画参数才会受到触发器控制。

#### 触发器语法

```css
button {
    // 样式属性...

    animation-trigger {
        // 动画参数（在触发器块内）
        x-animation: animation(10, 200)
        y-animation: animation(50, 150)
        width-animation: animation(100, 300)
        height-animation: animation(40, 80)

        // 触发条件
        window-click()           // 全窗口点击触发
        window-click(x, y, w, h) // 指定区域点击触发
        key-click: "A"           // 按键触发
        button-click: "命名空间"  // 按钮命名空间触发
    }
}
```

#### 触发条件类型

| 触发器 | 语法 | 说明 |
|--------|------|------|
| **window-click** | `window-click()` | 点击窗口任意位置触发 |
| **window-click** | `window-click(x, y, w, h)` | 点击指定区域触发（x, y为区域左上角，w, h为区域宽高） |
| **key-click** | `key-click: "键名"` | 按键触发（支持A-Z字母键） |
| **button-click** | `button-click: "命名空间"` | 点击指定命名空间的按钮触发 |

### 动画示例

#### 示例1：窗口点击触发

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

#### 示例2：按键触发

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

### 动画行为说明

1. **自动播放控制**：动画参数在 `animation-trigger {}` 块内时，不会在程序启动时自动播放
2. **触发激活**：只有满足触发条件时，动画才会被激活并开始执行
3. **动画顺序**：多个动画参数同时执行，从初始值线性插值到目标值
4. **单位**：所有动画值的单位为像素

---

## box 组件

在窗口中添加可更新的文本框，支持滚动。

### 语法

```xfawa
box {
    id: <标识符>
    x: <X坐标>
    y: <Y坐标>
    width: <宽度>
    height: <高度>
    text: "<初始文本>"
}
```

### 属性

| 属性 | 类型 | 说明 |
|------|------|------|
| `id` | string | box 的唯一标识符 |
| `x` | int | X坐标 |
| `y` | int | Y坐标 |
| `width` | int | box 宽度 |
| `height` | int | box 高度 |
| `text` | string | 初始文本内容 |

### 更新 box 内容

使用 `print` 函数更新 box 内容：

```xfawa
print("新内容", box_id)
```

### 滚动功能

当 box 内容超出可见区域时，可以使用鼠标滚轮上下滚动查看。

### 示例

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

## class 模型集合

在 `window` 块内定义 3D/2D 图形模型集合。

### 语法

```xfawa
class <名称> {
    <对象名> = <预设>(参数...)
}
```

### 约束

- `class` 只能在 `window` 子块内定义（.xfw 库文件除外）
- 每个 `class` 块内的图形对象会自动渲染到窗口

### 颜色字面量

支持 `#RGB`（3位）与 `#RRGGBB`（6位）格式的颜色字面量：

```xfawa
color=#FF8800    // 橙色
color=#00FF00    // 绿色
```

### 元组表达式

使用 `(x, y, z)` 形式传递位置、尺寸等参数：

```xfawa
position = (100, 50, 0)
size = (200, 100)
```

---

## x3d 对象（3D 渲染）

3D 图元对象。所有 `x3d` 对象共享一个统一的 3D 场景，采用 **SDF（符号距离场）光线步进** 渲染：

- **计算后端**：优先使用 OpenCL 加速（GPU 并行光线步进）；若 OpenCL 初始化失败，则自动回退到 CPU 参考后端。
- **显示后端**：OpenGL 纹理上传 + 全屏四边形显示。
- **一致性自检**：渲染器启动时会自动将 GPU 输出与 CPU 参考结果对比（球体/盒体/图元距离、场景距离、法线、阴影、光照、整帧渲染），确保两套后端输出一致。

### 预设列表

| 预设 | 说明 | 主要参数 |
|------|------|----------|
| `x3d.box` | 长方体 | position, size, color, rotation |
| `x3d.sphere` | 球体 | position, size, color, rotation |
| `x3d.plane` | 平面 | position, size, color, rotation |
| `x3d.cylinder` | 圆柱体 | position, size, color, rotation |
| `x3d.capsule` | 胶囊体 | position, size, color, rotation |
| `x3d.cone` | 圆锥体 | position, size, color, rotation |
| `x3d.torus` | 圆环 | position, size, color, rotation |
| `x3d.mesh` | 网格模型 | position, size, color, rotation |
| `x3d.camera` | 摄像机（非渲染对象） | position, yaw, pitch, fov |

### 参数说明

| 参数 | 类型 | 说明 |
|------|------|------|
| `position` | tuple | 3D 世界坐标 (x, y, z) |
| `size` | tuple | 尺寸 (sx, sy, sz) |
| `color` | color | 颜色（#RRGGBB） |
| `rotation` | float | 旋转角度（度，自动转弧度） |

### 渲染特性

- **统一场景**：所有 `x3d` 对象位于同一世界坐标系，按各自 `position` 摆放，组成一个整体场景。
- **平滑融合**：相互重叠的对象通过 smooth-union 平滑融合（融合系数 k=0.15），可拼出雪人、塔楼等组合造型。
- **光照模型**：天空光（方向归一化的 (1,1,1)）+ 漫反射 + 柔和阴影（SDF 阴影步进）+ 环境光遮蔽（AO）+ 高光（specular）+ 边缘光（rim）。
- **自适应步进**：光线步进最多 48 步，命中阈值 0.002。
- **内部分辨率**：支持 `renderScale < 1` 的低分辨率内部渲染，再通过 FSR 风格 EASU/RCAS 锐化放大到目标分辨率，提升性能。

### 摄像机

摄像机通过 `x3d.camera` 创建，是非渲染对象：

| 参数 | 说明 |
|------|------|
| `position` | 世界坐标 (x, y, z) |
| `yaw` | 水平朝向（度） |
| `pitch` | 垂直俯仰角（度，限制在 -89..89） |
| `fov` | 视场角（度） |

在 `loop` 游戏循环中可以实时控制摄像机：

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

### 示例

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

> 更多关于场景合成、光照模型与渲染管线的介绍，见 [3D 渲染高阶](./advanced/RenderingAdvanced.md)。

---

## x2d 对象（2D 渲染）

2D 图元对象。

### 预设列表

| 预设 | 说明 |
|------|------|
| `x2d.line` | 线段 |
| `x2d.rect` | 矩形 |
| `x2d.roundRect` | 圆角矩形 |
| `x2d.circle` | 圆 |
| `x2d.ellipse` | 椭圆 |
| `x2d.arc` | 圆弧 |
| `x2d.polygon` | 多边形 |
| `x2d.image` | 图片 |
| `x2d.text` | 文字 |

---

## loop 游戏循环

在 `window` 块内定义 `loop` 块，其内的语句每帧由 WM_TIMER 回调执行。

### 语法

```xfawa
loop {
    <每帧执行的语句>
}
```

### 示例

```xfawa
loop {
    if keyboard.w {
        camera.move.forward(0.1)
    }
    camera.look(yaw=mouse.dx, pitch=mouse.dy)
}
```

---

## 相关文档

- [3D 渲染高阶](./advanced/RenderingAdvanced.md)
- [窗口系统高阶用法](./advanced/WindowSystemAdvanced.md)
- [内置函数](./Builtins.md)
- [基础语法](./BasicSyntax.md)
