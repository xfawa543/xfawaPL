# 3d定义语法
block = x3d.box(
    position=(0, 0, 0)
    size=(1, 1, 1)
    radius=0.5
    height=1
    color=#FFFFFF
)
block是名称，x3d.box()是预设，()是参数。
如果是像 position=(0, 0, 0) 的参数，那么都遵循x，y，z的时序，如： position=(x, y, z)，size=(x, y, z)

class name{
   block = x3d.box(
    position=(0, 0, 0)
    size=(1, 1, 1)
    radius=0.5
    height=1
    color=#FFFFFF
  )
  block2 = x3d.box(
    position=(1, 0, 1)
    size=(1, 3, 3)
    radius=0.5
    height=1
    color=#FFFFFF
  )
}
class是类，name是类名。相当于一个模型集合，只有在xfw文件中定义才能在其他文件中导入。
不可导出，但可定义文件：xf
可得出：xfw
# 基础属性
- 1 每个Xraphics对象都拥有一个对象原点（Origin）默认情况下，所有2d与3d对象均以**几何中心**作为对象原点。
默认行为：
2D对象：
|----------------------|
|                      |
|         @<--(Origin) |
|                      |
|----------------------|
3D1对象：
         +------------------+
       /                   /|
     /                    / |
   /                     /  |
 /                      /   |
+---------------------+     +  
|                     |    /
|                     |   /
|         @<--(Origin)|  /
|                     | /
|                     |/  
+---------------------+
- 2 position表示对象原点（Origin）在世界坐标系中的位置。
- 3 size表示对象的尺寸。
- 4 radius表示圆角半径。
- 5 height表示高度。
- 6 color表示颜色。
- 7 预设：
x2d.line()

x2d.rect()

x2d.roundRect()

x2d.circle()

x2d.ellipse()

x2d.arc()

x2d.polygon()

x2d.image()

x2d.text()

---

x3d.box()

x3d.sphere()

x3d.plane()

x3d.cylinder()

x3d.capsule()

x3d.cone()

x3d.torus()

x3d.mesh()

---

3D 图元（x3d）

x3d.box()

长方体（Box）

可以表示：
正方体
长方体
房子
墙
箱子

例如：
x3d.box(
    size=(2,1,4)
)

---

x3d.sphere()

球体（Sphere）

用于：
球
星球
光球
水滴

---

x3d.plane()

平面（Plane）

就是一块二维平板。

一般作为：
地面
墙面
天空
水面
例如：
────────────

---

x3d.cylinder()

圆柱体（Cylinder）

例如：
木桩
水杯
管子
柱子

---

x3d.capsule()

胶囊体（Capsule）
长这样：
  ◜───◝
  │   │
  ◟───◞

两端是半球。
常用于：
人物碰撞体
药丸
手臂
游戏里几乎都会用。

---

x3d.cone()

圆锥体（Cone）

例如：
   ▲
  ▲▲▲
 ▲▲▲▲▲
用途：
圣诞树
路障
帽子

---

x3d.torus()

圆环（Torus）
就是甜甜圈。

◎

用途：
戒指
管道
特效

---

x3d.mesh()

网格模型（Mesh）

这是最重要的。
表示：
> 一个外部模型。
例如：
x3d.mesh(
    file="girl.obj"
)

以后：
obj
gltf
fbx
自己格式
都可以。

---

2D 图元（x2d）

---

x2d.line()

线段

例如：
──────────
画：
线
坐标轴
边框

---

x2d.rect()

矩形

例如：
┌──────┐
│      │
└──────┘

---

x2d.roundRect()

圆角矩形

例如：
╭──────╮
│      │
╰──────╯
按钮几乎都是它。

---

x2d.circle()

圆

例如：
○

---

x2d.ellipse()

椭圆

例如：
⬭
就是被拉长的圆。

---

x2d.arc()

圆弧

不是完整圆。
例如：
⌒
用途：
仪表盘
进度条

---

x2d.polygon()

多边形

例如：
三角形：
▲
五边形：
⬟
六边形：
⬢
开发者自己指定顶点。

---

x2d.image()
图片

例如：
PNG
JPG
WEBP
BMP
等等。

---

x2d.text()
文字
例如：
XFAWA

以后：
字体
字号
颜色
都可以设置。