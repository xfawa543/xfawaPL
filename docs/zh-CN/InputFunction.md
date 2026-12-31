# 输入函数 (input)

本文档介绍控制台输入函数 `input()` 的完整用法：读取输入、提示文本、按类型解析，以及失败与溢出的行为。

---

## 概述

`input()` 从控制台读取**一行**文本（自动去掉行尾的换行符和回车符）。它读到的内容天然是字符串，**具体是什么类型由接收变量的声明决定**：

- 不写转换（`string` / `auto` 接收）→ 原样文本
- 用数值类型接收（`int` / `long` / `float` / `double`）→ 按目标类型解析
- 解析失败退出、数值溢出崩溃（见[解析规则](#解析规则数值类型)）

---

## 基本用法

### 无参数

```xfawa
#demo {
    fn main() {
        string name = input()
        print("Hello, " + name)
    }
}
```

运行效果（`>` 后为用户输入）：

```
> Tom
Hello, Tom
```

### 带提示文本

`input("提示")` 在读取前先打印提示（类似 Python 的 `input("提示")`），提示必须是字符串表达式：

```xfawa
#demo {
    fn main() {
        string name = input("请输入你的名字: ")
        int age = input("年龄: ")
        print("你好, " + name)
        print(age)
    }
}
```

运行效果：

```
请输入你的名字: > Tom
年龄: > 12
你好, Tom
12
```

---

## 类型由声明决定

同样输入 `42`，不同声明得到不同结果：

| 声明 | 写法 | 输入 `42` 的结果 | 说明 |
|------|------|------------------|------|
| `string` | `string s = input()` | `"42"`（文本） | 原样接收，任何输入都合法 |
| `int` | `int n = input()` | `42` | 按整数解析，范围 ±2147483647 |
| `long` | `long l = input()` | `42` | 按整数解析，范围 ±2^63-1 |
| `float` | `float f = input()` | `42.000000` | 按单精度浮点解析 |
| `double` | `double d = input()` | `42.000000` | 按双精度浮点解析 |
| `bool` | `bool b = input()` | 只认 `true` / `false` / `1` / `0` | 其他输入报错退出 |
| `auto` | `auto s = input()` | `"42"`（文本） | auto 推导为 `string` |

> 注意：变量必须先声明类型（或 `auto`）再接收 `input()`。直接写 `x = input()` 是语法错误（见[常见错误](#常见错误)）。

---

## X.input() 类型化读取

`X.input()` 是"按类型读一行输入"的简写，与 `X(input())` 完全等价，同样支持提示参数：

```xfawa
auto n = int.input("编号: ")      // 等价 auto n = int(input("编号: "))
auto d = double.input()           // 等价 auto d = double(input())
auto s = string.input("城市: ")   // 等价 auto s = string(input("城市: "))
```

`auto` 直接采用 `X.input()` 的类型：`auto n = int.input()` 中 `n` 是 `int`。

---

## 解析规则（数值类型）

`int` / `long` / `float` / `double` 接收输入时遵循以下规则：

### 允许的格式

- 前后空白会被忽略：`"  42  "` 等价 `"42"`
- `int` / `long` 支持正负号：`-7`、`+7`
- `float` / `double` 支持小数与正负号：`2.5`、`-1.25`

### 失败：非数字 → 报错退出

输入不是合法数字、带多余字符或是空行时，打印 `[input error]` 并**退出程序**（退出码 1）：

```xfawa
int n = input()
print(n)
```

```
> abc
[input error] 'abc' is not a valid int
（程序退出，exit code = 1）
```

```
> 12abc
[input error] '12abc' is not a valid int
（不做前缀截断，整行视为非法）
```

### 溢出：超出范围 → 崩溃

数值超出目标类型范围时，打印 `[input error]` 后**崩溃**（abort，与除零崩溃同级）：

```
> 2147483648
[input error] '2147483648' overflows int
```

### 边界值

`int` 的边界值 `2147483647` 和 `-2147483648` 是合法输入，**不会崩溃**：

| 输入 | 目标类型 | 结果 |
|------|----------|------|
| `2147483647` | `int` | `2147483647` ✓ |
| `-2147483648` | `int` | `-2147483648` ✓ |
| `2147483648` | `int` | 溢出崩溃 |
| `-2147483649` | `int` | 溢出崩溃 |
| `99999999999999999999` | `long` | 溢出崩溃 |

### bool 的合法输入

`bool b = input()` 只接受以下四种（忽略前后空白）：

- `true` → `1`
- `false` → `0`
- `1` → `1`
- `0` → `0`

其他任何输入（包括 `TRUE`、`yes`、`01`）都会报错退出。

---

## 与类型转换的关系

`input()` 读到的是文本；数值类型是"解析"出来的。两者可以拆开写：

```xfawa
auto s = input()          // s 是 string
int n = int(s)            // 用转换函数解析文本
```

声明时直接组合 `X(input())` 也是合法的，但**转换类型必须与声明类型一致**：

```xfawa
int n = int(input())      // ✓ 合法
long n = int(input())     // ✗ 编译错误：转换类型 'int' 必须与声明类型 'long' 一致
auto n = int(input())     // ✓ auto 直接采用转换类型
```

转换函数的完整规则见[内置函数](./Builtins.md)。

---

## 常见错误

| 写法 | 结果 | 修正 |
|------|------|------|
| `x = input()`（不写类型） | 语法错误：变量必须声明类型 | `auto x = input()` 或 `string x = input()` |
| `input(42)`（提示不是字符串） | 编译错误：提示必须是字符串 | `input("42")` 或 `input(string(42))` |
| `input("a", "b")`（多个参数） | 编译错误：最多一个参数 | 只保留一个提示 |
| 给 `int` 输入 `abc` | 运行时退出：`[input error] ... is not a valid int` | 输入合法整数，或改用 `string` 接收 |
| 给 `int` 输入 `2147483648` | 崩溃：`[input error] ... overflows int` | 改用 `long` 接收 |

---

## 相关文档

- [内置函数](./Builtins.md) — 类型转换函数与 X.input()
- [数据类型](./DataTypes.md) — 各类型的范围与转换规则
- [常见错误](./CommonErrors.md) — 编译与运行中的常见报错
