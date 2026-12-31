# xfawaPL 编译器支持语法文档

## 版本信息

- **编译器版本**: 1.0.0-a.12
- **Mods识别内核版本**: mods-a-1.0.1
- **LLVM后端**: 持续维护

---

## 一、基础语法

### 1.1 代码块 (Block)

代码块是 xfawaPL 的基本组织单元，使用 `#` 符号定义。

```xfawa
#block_name {
    // 代码内容
}
```

**规则**:
- 块名称必须是有效标识符
- 一个源文件可以包含多个代码块
- 每个代码块可以包含函数定义

**示例**:
```xfawa
#MainModule {
    fn main() {
        print("Hello from MainModule")
    }
}

#HelperModule {
    fn helper() {
        print("Helper function")
    }
}
```

### 1.2 函数定义 (Function)

使用 `fn` 关键字定义函数。

```xfawa
fn function_name(param1, param2) {
    // 函数体
}
```

**规则**:
- 函数必须在代码块内定义
- 一个代码块内不能定义两个同级函数（可在函数内嵌套定义）
- `main` 函数是程序入口点
- 参数列表可以为空

**示例**:
```xfawa
#app {
    fn main() {
        print("Entry point")
    }
    
    fn greet(name) {
        print(name)
    }
}
```

### 1.3 注释 (Comments)

支持单行注释和多行注释。

```xfawa
// 单行注释

/* 
   多行注释
   可以跨越多行
*/
```

**示例**:
```xfawa
#example {
    fn main() {
        // 这是单行注释
        print("Hello") // 行尾注释
        
        /* 
         * 这是多行注释
         * 可以包含任何字符：@#$%^&*()
         */
    }
}
```

---

## 二、数据类型

### 2.1 基本类型

| 类型 | 关键字 | 说明 | 示例 |
|------|--------|------|------|
| 整数 | `int` | 32位有符号整数 | `int a = 42` |
| 浮点数 | `float` | 单精度浮点数 | `float b = 3.14` |
| 布尔值 | `bool` | 布尔类型 | `bool c = true` |

### 2.2 变量声明

#### 显式类型声明
```xfawa
int a = 1
float b = 3.14
bool c = true
```

#### 隐式类型声明（会产生编译警告）
```xfawa
a = 1          // 警告：建议使用显式类型声明
```

### 2.3 字面量

```xfawa
// 数字字面量
int num = 42
float pi = 3.14159

// 布尔字面量
bool yes = true
bool no = false

// 字符串字面量
string text = "Hello, xfawaPL!"
```

### 2.4 数组

#### 数组定义
```xfawa
// 显式元素列表
int arr1 = [1, 2, 3, 4, 5]

// 范围语法
int arr2 = [1...10]    // 1到10的数组
```

#### 数组索引
```xfawa
int arr = [1, 2, 3, 4, 5]
print(arr[0])      // 访问第一个元素
print(arr[-1])     // 访问最后一个元素
print(arr[2])      // 访问第三个元素
```

#### 数组范围
```xfawa
int arr = [1...10]
int sub = arr[2...5]   // 获取子数组
```

---

## 三、运算符

### 3.1 算术运算符

| 运算符 | 说明 | 示例 |
|--------|------|------|
| `+` | 加法 | `a + b` |
| `-` | 减法 | `a - b` |
| `*` | 乘法 | `a * b` |
| `/` | 除法 | `a / b` |
| `%` | 取模 | `a % b` |

### 3.2 比较运算符

| 运算符 | 说明 | 示例 |
|--------|------|------|
| `==` | 等于 | `a == b` |
| `!=` | 不等于 | `a != b` |
| `<` | 小于 | `a < b` |
| `<=` | 小于等于 | `a <= b` |
| `>` | 大于 | `a > b` |
| `>=` | 大于等于 | `a >= b` |

### 3.3 逻辑运算符

| 运算符 | 说明 | 示例 |
|--------|------|------|
| `&&` | 逻辑与 | `a && b` |
| `\|\|` | 逻辑或 | `a \|\| b` |
| `!` | 逻辑非 | `!a` |

### 3.4 赋值运算符

| 运算符 | 说明 | 示例 |
|--------|------|------|
| `=` | 赋值 | `a = 10` |

### 3.5 其他运算符

| 运算符 | 说明 | 示例 |
|--------|------|------|
| `...` | 范围运算符 | `[1...10]` |

---

## 四、控制流

### 4.1 条件语句 (if/else)

#### 基本 if 语句
```xfawa
if condition {
    // 条件为真时执行
}
```

#### if-else 语句
```xfawa
if condition {
    // 条件为真时执行
}
else {
    // 条件为假时执行
}
```

#### if-else if-else 链
```xfawa
int score = 75

if score >= 90 {
    print("优秀")
}
else if score >= 80 {
    print("良好")
}
else if score >= 60 {
    print("及格")
}
else {
    print("不及格")
}
```

### 4.2 循环语句

#### while 循环
```xfawa
int i = 0
while (i < 10) {
    print(i)
    i = i + 1
}
```

#### for-in 循环
```xfawa
int arr = [1, 2, 3, 4, 5]
for item in arr {
    print(item)
}

// 使用范围
for i in [1...10] {
    print(i)
}
```

#### break 语句
```xfawa
int i = 0
while (i < 100) {
    if i == 5 {
        break    // 跳出循环
    }
    print(i)
    i = i + 1
}
```

### 4.3 返回语句

```xfawa
fn add(a, b) {
    return a + b
}
```

---

## 五、内置函数

### 5.1 输出函数

#### print
输出内容到控制台或指定目标。

```xfawa
// 输出到控制台
print("Hello, World!")
print(42)
print(variable)

// 输出到窗口组件
print("message", box_id)
```

### 5.2 随机函数

#### rnd
生成随机数。

```xfawa
// 从数组中随机选择一个元素
int arr = [1, 2, 3, 4, 5]
int random_element = rnd(arr)

// 生成指定范围内的随机整数
int random_num = rnd(1, 100)    // 1到100之间的随机数
```

---

## 六、模块导入

### 6.1 import 语句

用于导入 mod 文件。

```xfawa
// 导入 mod（自动添加 .xfmod 后缀）
import "mod_name"

// 或使用完整文件名
import "mod_name.xfmod"
```

### 6.2 %import 指令

特殊导入指令，用于在预处理阶段导入。

```xfawa
%import "prob"
```

---

## 七、窗口系统 (Xraphics)

### 7.1 window 语句

创建原生窗口应用程序。

```xfawa
window {
    width: 420
    height: 260
    title: "Window Title"
    color: red
}
```

#### 窗口属性

| 属性 | 类型 | 说明 |
|------|------|------|
| `width` | 整数 | 窗口宽度 |
| `height` / `high` | 整数 | 窗口高度 |
| `title` | 字符串 | 窗口标题 |
| `color` | 字符串 | 窗口背景颜色 |
| `style` | 字符串 | 窗口样式 |

### 7.2 button 组件

在窗口中添加按钮。

```xfawa
window {
    width: 480
    height: 320
    title: "Button Demo"

    button {
        x: 24
        y: 24
        width: 140
        height: 40
        text: "Click me"

        // 按钮点击时执行的代码
        print("Button clicked!")
    }
}
```

#### 按钮属性

| 属性 | 类型 | 说明 |
|------|------|------|
| `x` | 整数 | X坐标 |
| `y` | 整数 | Y坐标 |
| `width` | 整数 | 按钮宽度 |
| `height` / `high` | 整数 | 按钮高度 |
| `text` / `title` | 字符串 | 按钮文本 |

### 7.2.1 XSS 样式系统

使用 XSS (xfawa Style Sheets) 文件定义组件样式。

**XSS 文件格式**:
```css
button {
    background-color: #2d7ff9
    text-color: white
    border-radius: 8
    border-width: 1
    border-color: #1d4fa0
}
```

**样式属性**:

| 属性 | 类型 | 说明 |
|------|------|------|
| `background-color` | 颜色 | 背景颜色（十六进制） |
| `text-color` | 颜色 | 文本颜色 |
| `border-radius` | 整数 | 圆角半径 |
| `border-width` | 整数 | 边框宽度 |
| `border-color` | 颜色 | 边框颜色 |

**使用方式**:
```xfawa
window {
    width: 600
    height: 400
    title: "Styled Window"
    style: "styles.xss"

    button {
        x: 10
        y: 10
        width: 120
        height: 40
        text: "Styled Button"
        print("Clicked")
    }
}
```

### 7.2.2 动画触发器系统

在 XSS 文件中定义动画效果和触发条件。

**动画参数**:

| 参数 | 说明 | 示例 |
|------|------|------|
| `x-animation` | X轴移动动画 | `x-animation: animation(10, 200)` |
| `y-animation` | Y轴移动动画 | `y-animation: animation(50, 150)` |
| `width-animation` | 宽度变化动画 | `width-animation: animation(100, 300)` |
| `height-animation` | 高度变化动画 | `height-animation: animation(40, 80)` |

**动画语法**:
```css
animation(初始值, 目标值)
```

**触发器语法**:
```css
button {
    background-color: #2d7ff9
    text-color: white

    animation-trigger {
        x-animation: animation(10, 200)
        y-animation: animation(50, 150)
        width-animation: animation(100, 300)
        height-animation: animation(40, 80)

        window-click()
        key-click: "A"
        button-click: "namespace"
    }
}
```

**触发条件类型**:

| 触发器 | 语法 | 说明 |
|--------|------|------|
| **window-click** | `window-click()` | 点击窗口任意位置触发 |
| **window-click** | `window-click(x, y, w, h)` | 点击指定区域触发 |
| **key-click** | `key-click: "键名"` | 按键触发（A-Z） |
| **button-click** | `button-click: "命名空间"` | 按钮命名空间触发 |

**完整示例**:
```xfawa
#animation_demo {
    fn main() {
        window {
            width: 600
            height: 400
            title: "Animation Demo"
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

**animation.xss**:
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

**动画行为**:
- 动画参数在 `animation-trigger {}` 块内时，不会自动播放
- 只有满足触发条件时，动画才会被激活
- 多个动画参数同时执行，线性插值
- 所有动画值的单位为像素

### 7.3 text 组件

在窗口中添加文本显示。

```xfawa
text {
    x: 32
    y: 12
    width: 260
    height: 24
    text: "Display text"
}
```

### 7.4 box 组件

在窗口中添加可更新的文本框。

```xfawa
box {
    id: logbox
    x: 280
    y: 32
    width: 200
    height: 180
    text: "Initial text"
}
```

#### 使用 print 更新 box 内容
```xfawa
print("New content", logbox)
```

### 7.5 完整窗口示例

```xfawa
#app {
    fn main() {
        window {
            width: 520
            height: 360
            title: "xfawa window demo"
            color: cyan

            text {
                x: 32
                y: 12
                width: 260
                height: 24
                text: "Welcome to xfawaPL"
            }

            box {
                id: logbox
                x: 280
                y: 32
                width: 200
                height: 180
                text: "Log output"
            }

            button {
                x: 32
                y: 32
                width: 180
                height: 44
                text: "Run"

                int count = 0
                while (count < 5) {
                    print(count, logbox)
                    count = count + 1
                }
            }
        }
    }
}
```

---

## 八、Mods 系统

### 8.1 概述

Mods 系统是 xfawaPL 的模块化扩展机制，允许：
- 修改关键字
- 添加自定义语法
- 导出公共函数
- 定义元信息

### 8.2 元信息块 (#[meta])

元信息块用于存储 mod 文件的作者、版本等元数据。

```xfawa
#[meta] { 
  author: xfawa 
  version: 1.0.0
  description: "A custom mod"
  license: MIT
}
```

#### 支持的属性

| 属性 | 类型 | 说明 |
|------|------|------|
| `author` | 字符串 | mod 作者 |
| `version` | 字符串/数字 | mod 版本号 |
| `description` | 字符串 | mod 描述 |
| `license` | 字符串 | 许可证类型 |

#### 特性
- 元信息块是可选的
- 每个 mod 文件建议只包含一个元信息块
- 元信息块可以出现在文件的任意位置

### 8.3 Mod 文件结构

```
#[meta] {
    author: your_name
    version: 1.0.0
}

#mod_name {
    fn main() {
        // 语法修改
        "old_keyword" => "new_keyword"
        
        // 公共函数定义
        fn namespace:functionName() {
            // ...
        }
        
        // 内部函数定义
        fn internalFunc() {
            // ...
        }
    }
    
    // 语法添加
    @add {
        name: syntaxName
        syntax: ...
        logic: ...
    }
}
```

### 8.4 语法修改

将 xfawaPL 的关键字替换为自定义名称。

```xfawa
#keyword_mod {
    fn main() {
        "print" => "pr"
        "if" => "wiw"
        "else" => "bv"
    }
}
```

使用修改后的语法：
```xfawa
wiw condition {
    pr("True")
}
bv {
    pr("False")
}
```

### 8.5 语法添加 (@add)

使用 `@add` 指令添加全新的语法结构。

#### 语法格式
```xfawa
@add {
    name: <语法名称>
    syntax: <语法模式>
    logic: {
        <逻辑实现>
    }
}
```

#### 参数占位符
- `<param_name>`: 普通参数
- `<action>`: 代码块参数

#### 示例：概率执行语法
```xfawa
#prob_syntax {
    @add {
        name: prob
        syntax: prob <min_value> <max_value> { <action> }
        logic: {
            int prob_p = rnd(<min_value>, <max_value>)
            int prob_r = rnd(1, 100)
            if prob_r <= prob_p {
                <action>
            }
        }
    }
}
```

使用自定义语法：
```xfawa
%import "prob"

#Test {
    fn main() {
        prob 30 50 {
            print("30-50% chance triggered!")
        }
    }
}
```

#### 限制
- 单个 mod 最多添加 256 个自定义语法
- 语法名称必须唯一

### 8.6 公共函数导出

定义可被外部调用的公共函数。

```xfawa
#pub {
    fn main() {
        fn pub:test() {
            print("Public function")
        }
    }
}
```

调用方式：
```xfawa
import "pub"

#app {
    fn main() {
        pub:test()
    }
}
```

### 8.7 内部函数

不带命名空间的函数仅在 mod 内部可见。

```xfawa
#pub_with_internal {
    fn main() {
        fn pub:publicFunc() {
            print("Public function")
        }
        
        fn helper() {
            print("Internal helper")
        }
    }
}
```

### 8.8 命名空间

#### 保留命名空间

以下命名空间被系统保留，用户无法使用：

| 命名空间 | 用途 |
|----------|------|
| `core` | 核心功能 |
| `sys` | 系统功能 |
| `runtime` | 运行时功能 |
| `compiler` | 编译器功能 |
| `internal` | 内部功能 |
| `builtin` | 内置功能 |
| `std` | 标准库 |
| `ext` | 扩展功能 |
| `lib` | 库功能 |

#### 命名空间规则
- 不能使用保留命名空间
- 不能使用多级命名空间（如 `pub:xxx:xxx`）

#### 有效示例
```xfawa
fn pub:myFunction() {}      // 有效
fn mylib:helper() {}        // 有效
fn utils:process() {}       // 有效
```

#### 无效示例
```xfawa
fn core:test() {}           // 错误：core 是保留命名空间
fn pub:sub:func() {}        // 错误：多级命名空间
```

---

## 九、完整语法示例

### 9.1 基础程序

```xfawa
#hello {
    fn main() {
        print("Hello, xfawaPL!")
    }
}
```

### 9.2 变量与运算

```xfawa
#variables {
    fn main() {
        int a = 10
        int b = 20
        int sum = a + b
        int product = a * b
        
        print("Sum:")
        print(sum)
        print("Product:")
        print(product)
    }
}
```

### 9.3 条件判断

```xfawa
#conditions {
    fn main() {
        int score = 85
        
        if score >= 90 {
            print("Excellent")
        }
        else if score >= 80 {
            print("Good")
        }
        else if score >= 60 {
            print("Pass")
        }
        else {
            print("Fail")
        }
    }
}
```

### 9.4 循环

```xfawa
#loops {
    fn main() {
        // while 循环
        int i = 0
        while (i < 5) {
            print(i)
            i = i + 1
        }
        
        // for-in 循环
        int arr = [10, 20, 30, 40, 50]
        for num in arr {
            print(num)
        }
        
        // 范围循环
        for n in [1...10] {
            print(n)
        }
    }
}
```

### 9.5 数组操作

```xfawa
#arrays {
    fn main() {
        int numbers = [1, 2, 3, 4, 5]
        
        // 访问元素
        print(numbers[0])
        print(numbers[-1])
        
        // 随机选择
        int random = rnd(numbers)
        print(random)
        
        // 范围数组
        int range = [1...100]
        int random_in_range = rnd(range)
        print(random_in_range)
    }
}
```

### 9.6 使用 Mod

```xfawa
%import "prob"

#mod_example {
    fn main() {
        print("Testing prob syntax:")
        
        prob 30 50 {
            print("30-50% triggered!")
        }
        
        prob 50 70 {
            print("50-70% triggered!")
        }
    }
}
```

---

## 十、关键字列表

| 关键字 | 用途 |
|--------|------|
| `fn` | 函数定义 |
| `if` | 条件判断 |
| `else` | 否则分支 |
| `while` | 循环 |
| `for` | for-in 循环 |
| `break` | 跳出循环 |
| `return` | 返回 |
| `true` | 布尔真 |
| `false` | 布尔假 |
| `print` | 打印输出 |
| `import` | 导入模块 |
| `int` | 整数类型 |
| `float` | 浮点类型 |
| `bool` | 布尔类型 |
| `window` | 窗口定义 |

---

## 十一、Mods 系统专用关键字

| 关键字 | 用途 |
|--------|------|
| `name` | 语法名称定义 |
| `syntax` | 语法定义 |
| `logic` | 逻辑实现 |
| `action` | 动作占位符 |

---

## 十二、Mods 系统专用运算符

| 运算符 | 说明 |
|--------|------|
| `=>` | 映射箭头（用于语法修改） |
| `->` | 箭头 |
| `@` | 指令前缀（如 @add） |

---

## 十三、注意事项

1. **无分号设计**: xfawaPL 不需要分号结尾
2. **main 函数**: 程序入口点，名称具有特殊意义
3. **代码块限制**: 一个代码块内不能定义两个同级函数
4. **隐式类型警告**: 建议使用显式类型声明
5. **Mod 导入**: 如果代码没有导入 mod，则跳过 mod 检查步骤直接编译
6. **整数范围**: 整数字面量有效范围为 0 到 2147483647（负数通过一元减号实现）
