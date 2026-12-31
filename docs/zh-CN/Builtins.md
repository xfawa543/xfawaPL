# 内置函数 (Built-in Functions)

本文档介绍 xfawaPL 的内置函数。

---

## 输出函数

### print

输出内容到控制台或指定目标。

#### 语法

```xfawa
print(value)              // 输出到控制台
print(value, box_id)      // 输出到窗口组件
```

#### 参数

| 参数 | 类型 | 说明 |
|------|------|------|
| `value` | 任意 | 要输出的值 |
| `box_id` | string | 窗口中的 box 组件 ID |

#### 示例

```xfawa
#print_demo {
    fn main() {
        print("Hello, World!")
        print(42)
        print(3.14)
        print(true)
        
        int arr = [1, 2, 3]
        print(arr)
    }
}
```

#### 输出到窗口组件

```xfawa
#window_print {
    fn main() {
        window {
            width: 400
            height: 300
            title: "Print Demo"
            
            box {
                id: output
                x: 50
                y: 50
                width: 300
                height: 200
                text: "Output here"
            }
            
            button {
                x: 150
                y: 260
                width: 100
                height: 30
                text: "Print"
                
                print("Button clicked!", output)
            }
        }
    }
}
```

---

## 随机函数

### rnd

生成随机数或从数组中随机选择元素。

#### 语法

```xfawa
rnd(array)           // 从数组中随机选择一个元素
rnd(min, max)        // 生成 min 到 max 之间的随机整数
```

#### 参数

| 参数 | 类型 | 说明 |
|------|------|------|
| `array` | array | 数组 |
| `min` | int | 最小值 |
| `max` | int | 最大值 |

#### 返回值

- 从数组选择：返回数组中的随机元素
- 范围随机：返回 min 到 max 之间的随机整数

#### 示例

```xfawa
#rnd_demo {
    fn main() {
        int arr = [1, 2, 3, 4, 5]
        
        print("从数组随机选择:")
        print(rnd(arr))
        
        print("1到10随机数:")
        print(rnd(1, 10))
        
        print("1到100随机数:")
        print(rnd(1, 100))
    }
}
```

---

## 输入系统 (Input System)

### 控制台输入 input()

`input()` 读取一行控制台输入（自动去掉行尾换行符），返回值类型由接收变量的声明决定；可以传入提示文本，读取前先打印（类似 Python 的 `input("提示")`）：

```xfawa
string name = input("请输入你的名字: ")
int age = input("年龄: ")
double x = input()        // 按双精度浮点解析（如 "2.5" → 2.5）
float f = input()         // 按单精度浮点解析
long l = input()          // 按整数解析（范围 ±2^63-1）
bool b = input()          // 只认 true / false / 1 / 0
auto s = input()          // auto 推导为 string
auto c = string.input("城市: ")   // X.input() 同样支持提示
```

数值类型的解析规则：

- 允许前后空白（`"  42  "` 等价 `"42"`）
- **非数字或带多余字符（如 `"abc"`、`"12abc"`、空回车）→ 打印 `[input error] ... is not a valid int` 并退出**
- **数值超出范围（如给 `int` 输入 `"2147483648"`）→ 打印 `[input error] ... overflows int` 并崩溃**
- `int` 边界值 `2147483647` / `-2147483648` 合法，不会崩溃

变量必须先声明类型（或 `auto`），再接收 `input()`。

> 完整的解析规则、失败/溢出行为与常见错误见 [输入函数](./InputFunction.md)。

### 类型转换函数与 X.input()

通用转换函数(可在任意表达式使用),转换规则:

| 转换 | 行为 |
|------|------|
| `int(x)` ← float/double | 向零截断(`int(3.9)` → `3`) |
| `int(x)` ← long | 值在 ±2147483647 内正常;**越界打印 `[conversion error] ... overflows int` 后崩溃** |
| `long(x)` ← int | 直接提升,无损 |
| `int`/`long`/`float`/`double`/`bool`(x) ← string | 按目标类型解析,规则同 `input()`(失败退出、溢出崩溃) |
| `string(x)` ← 任何 | 转成文本(`string(1.5)` → `"1.500000"`,`string(true)` → `"true"`) |
| `bool(x)` ← 数值 | 非零为 `true` |

`X.input()` 是"按类型读一行输入"的简写,与 `X(x)` 的 string 转换完全等价:

```xfawa
auto n = int.input()      // 等价 auto n = int(input())
auto d = double.input()   // 等价 auto d = double(input())
auto s = string.input()   // 等价 auto s = string(input())
```

声明变量时,转换类型必须与声明类型一致(`int n = int(...)` 合法,`long n = int(...)` 是编译错误);`auto` 则直接采用转换类型。

### 鼠标与键盘输入

xfawaPL 内置鼠标与键盘输入变量，可在 `loop {}` 或按钮事件中读取用户输入。

### 鼠标输入 (Mouse)

| 变量 | 类型 | 说明 |
|------|------|------|
| `mouse.x` | int | 鼠标当前 X 坐标 |
| `mouse.y` | int | 鼠标当前 Y 坐标 |
| `mouse.dx` | int | 当前帧鼠标水平移动距离 |
| `mouse.dy` | int | 当前帧鼠标垂直移动距离 |
| `mouse.left` | bool | 左键是否按下 |
| `mouse.right` | bool | 右键是否按下 |
| `mouse.middle` | bool | 中键是否按下 |
| `mouse.wheel` | int | 滚轮滚动值 |

```xfawa
loop {
    if mouse.left {
        print("左键按下")
    }
    camera.look(yaw=mouse.dx, pitch=mouse.dy)
}
```

### 键盘输入 (Keyboard)

所有按键返回布尔值（`true` = 按下，`false` = 未按下）。

| 变量 | 说明 |
|------|------|
| `keyboard.w` | W 键 |
| `keyboard.a` | A 键 |
| `keyboard.s` | S 键 |
| `keyboard.d` | D 键 |
| `keyboard.space` | 空格键 |
| `keyboard.shift` | Shift 键 |
| `keyboard.ctrl` | Ctrl 键 |

```xfawa
loop {
    if keyboard.w {
        camera.move.forward(0.1)
    }
    if keyboard.shift {
        camera.move.forward(0.2)
    }
}
```

---

## 相关文档

- [内置函数高阶用法](./advanced/BuiltinsAdvanced.md)
- [控制流](./ControlFlow.md)
- [窗口系统](./WindowSystem.md)
