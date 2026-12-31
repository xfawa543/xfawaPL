# 3D 渲染高阶用法

本文档介绍 3D 渲染系统的场景合成、光照模型、摄像机控制与渲染管线。

---

## 场景合成

所有 `x3d` 对象共享同一个世界坐标系，按各自的 `position` 摆放，组成一个统一的 3D 场景。

### 平滑融合（Smooth Union）

相互重叠的对象通过 **smooth-union** 平滑融合，融合系数 `k=0.15`：

```
d = smoothUnion(d1, d2, 0.15)
```

因此不需要担心对象穿模——重叠部分会自然"焊接"成一个整体。这非常适合拼接组合造型：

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

### 塔式堆叠

不同图元可以沿 y 轴叠放成塔楼，前一层与后一层之间会自动产生柔和的过渡阴影：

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

> 注意：重叠区属于 smooth-union 的融合带，法线会同时受两侧图元影响，此处环境光遮蔽（AO）更强、颜色偏暗，这是正确的接触阴影，而非渲染错误。

---

## 光照模型

渲染使用以下光照公式计算每个命中像素的颜色：

```
lighting = 0.25 + diffuse * 0.95 * shadow
color    = albedo * lighting * ao + spec * 0.35 + rim
```

| 分量 | 说明 |
|------|------|
| 天空光（sky light） | 恒定方向 `ld = (0.577, 0.577, 0.577)`（归一化 (1,1,1)），提供最低 0.25 的环境亮度 |
| 漫反射（diffuse） | `max(0, dot(n, ld))`，随表面法线与光源夹角变化 |
| 柔和阴影（shadow） | SDF 阴影步进，最多 12 步，柔化系数 k=8，返回 0..1 |
| 环境光遮蔽（AO） | 沿法线探测 4 个采样点（h=0.01..0.37），模拟缝隙/接触处的变暗 |
| 高光（specular） | `pow(max(0, dot(n, halfDir)), 4) * 0.35`，其中 halfDir 是视线与光源的半程向量 |
| 边缘光（rim） | `pow(1 - max(0, dot(n, -rd)), 2) * 0.25`，描边轮廓光 |

因此：面向天空的表面更亮，朝向暗处或接触带（AO 强）的表面更暗，边缘处有高光与轮廓光。

---

## 摄像机控制

摄像机通过 `x3d.camera` 创建，只存在一个活动摄像机，`yaw`/`pitch`/`fov` 均以度为单位：

```xfawa
camera = x3d.camera(
    position=(0, 3, 7)
    yaw=0
    pitch=5
    fov=65
)
```

在 `loop` 中实时控制：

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

| 方法 | 说明 |
|------|------|
| `camera.move.forward/backward/left/right/up/down(d)` | 沿对应方向移动 d 个单位 |
| `camera.look(yaw, pitch)` | 累加式旋转视角（增量），pitch 自动限制在 -89..89 度 |

---

## 渲染管线与后端

3D 渲染采用 **SDF 光线步进**，整体分为三部分：

```
场景对象 ──> 计算后端 ──> 像素缓冲 ──> 显示后端
              │
       OpenCL（GPU，优先）
       CPU 参考（回退）
```

| 后端 | 类型 | 说明 |
|------|------|------|
| OpenCL | 计算 | GPU 并行光线步进，每像素一个工作项，性能最高 |
| CPU | 计算 | 参考实现，OpenCL 初始化失败时自动回退 |
| OpenGL | 显示 | 把像素缓冲上传为纹理，再绘制全屏四边形 |

启动时渲染器会自动执行 **一致性自检**，将 GPU 与 CPU 参考结果逐一对比：

- sdSphere / sdBox / sdPrimitive（图元距离场）
- sdSceneMulti（多对象场景距离场）
- sdNormal（四面体法线）
- sdShadow / sdLighting / sdRender（整帧渲染）

只有全部通过才认为后端正确，任何不一致都会在控制台输出 FAIL。

---

## 性能与调优

| 手段 | 说明 |
|------|------|
| 内部分辨率 `renderScale < 1` | 以更低分辨率渲染，再用 FSR 风格 EASU/RCAS 锐化放大，显著降低计算量 |
| 光线步进预算 | 最多 48 步，命中阈值 0.002 |
| 场景对象数量 | 对象越少步进越快；重叠对象利用 smooth-union 合并可减少遮挡计算 |
| 法线步长 | 四面体法线有限差分步长 h=0.003，只影响表面法线精度 |

---

## 完整示例：图元塔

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

## 相关文档

- [窗口系统（x3d 3D 渲染）](../WindowSystem.md)
- [窗口系统高阶用法](./WindowSystemAdvanced.md)
- [内置函数](./BuiltinsAdvanced.md)
