# 数据类型 (Data Types)

本文档介绍 xfawaPL 支持的数据类型。

---

## 基本类型

| 类型 | 关键字 | 说明 | 示例 |
|------|--------|------|------|
| 整数 | `int` | 32位有符号整数 | `int a = 42` |
| 长整数 | `long` | 64位有符号整数 | `long b = 3000000000` |
| 浮点数 | `float` | 单精度浮点数（32位） | `float c = 3.14` |
| 双精度浮点数 | `double` | 双精度浮点数（64位） | `double e = 3.1415926535` |
| 布尔值 | `bool` | 布尔类型 | `bool d = true` |
| 字符串 | `string` | 字符串类型 | `string s = "Hello"` |

---

## 变量声明

### 显式类型声明（推荐）

```xfawa
int a = 1
long b = 3000000000
float c = 3.14
double e = 3.1415926535
bool d = true
string s = "Hello, xfawaPL!"
```

### 自动类型推导（auto）

```xfawa
auto a = 1          // 推导为 int
auto big = 3000000000   // 推导为 long
auto f = 1.5        // 推导为 float
auto d = 2.5 * f    // 推导为 double
auto t = true       // 推导为 bool
auto s = "hello"    // 推导为 string
auto arr = [1.5, 2.5]   // 推导为 float 数组
auto rng = [1...5]      // 推导为 int 数组
auto name = input()     // 推导为 string
```

> 注意：**不写类型直接赋值（如 `x = 1`）现在是语法错误**。声明变量时必须写出类型（`int x = 1`）或使用 `auto`（`auto x = 1`）。已声明的变量可以直接重新赋值（`x = 2`）。

---

## 字面量

### 数字字面量

```xfawa
int num = 42
int max = 2147483647        // 整数最大值
long bigNum = 3000000000    // 超过32位的整数使用 long
long maxLong = 9223372036854775807  // long 最大值
float pi = 3.14159
double precise = 3.1415926535
double scientific = 1.5e10  // 科学计数法（e/E + 可选正负号）
double tiny = 2.5e-3
```

### 整数范围

- 整数 (int) 字面量有效范围：`-2147483648` 到 `2147483647`
- 长整数 (long) 字面量有效范围：`-9223372036854775808` 到 `9223372036854775807`
- 负数通过一元减号实现：`int neg = -42`

### 浮点范围

- `float`：约 `±3.4e38`，有效精度约 7 位十进制数字
- `double`：约 `±1.8e308`，有效精度约 15 位十进制数字
- 浮点字面量默认是 `float`；当它与 `double` 变量或表达式一起运算时，结果提升为 `double`
- `float` 与 `double` 都可以直接作为 `if` / `while` 的条件，`0.0` 视为假，非零视为真

### 布尔字面量

```xfawa
bool yes = true
bool no = false
```

### 字符串字面量

```xfawa
string text = "Hello, xfawaPL!"
string empty = ""
string multiline = "Line1\nLine2"    // 支持转义字符
```

#### 转义字符

| 转义序列 | 说明 |
|---------|------|
| `\n` | 换行符 |
| `\t` | 制表符 |
| `\r` | 回车符 |
| `\\` | 反斜杠 |
| `\"` | 双引号 |
| `\0` | 空字符 |

---

## 数组

### 数组定义

#### 显式元素列表

```xfawa
int arr1 = [1, 2, 3, 4, 5]
int arr2 = [10, 20, 30]
float arr3 = [1.5, 2.25, 3.75]
double arr4 = [1.5, 2.25, 3.125]
```

数组元素类型由左侧声明决定。例如 `double arr4 = [1.5, 2.25]` 会在内存中生成 8 字节的双精度元素；省略类型时，含小数的数组默认为 `float`。

#### 范围语法

范围写法 `[a...b]` 支持所有数值与布尔类型，元素按左侧声明类型生成：

```xfawa
int arr1 = [1...10]      // 1到10的数组
int arr2 = [0...100]     // 0到100的数组
long arr3 = [1...100]    // long 元素
float arr4 = [1...10]    // 1.0 到 10.0
double arr5 = [1...100]  // 1.0 到 100.0
bool arr6 = [0...1]      // false、true
```

`string` 不支持范围写法（无法从整数范围生成字符串元素）。

### 数组索引

```xfawa
int arr = [1, 2, 3, 4, 5]

print(arr[0])      // 访问第一个元素，输出：1
print(arr[2])      // 访问第三个元素，输出：3
print(arr[-1])     // 访问最后一个元素，输出：5
print(arr[-2])     // 访问倒数第二个元素，输出：4
```

### 数组范围

```xfawa
int arr = [1...10]
int sub = arr[2...5]    // 获取索引2到5的子数组
```

### 数组遍历

```xfawa
int arr = [1, 2, 3, 4, 5]

for item in arr {
    print(item)
}
```

---

## 类型转换

xfawaPL 是静态类型语言，类型在编译时确定。赋值、函数传参和返回值时，编译器会按目标类型自动插入数值转换。

### 数值类型提升

- `int` → `long` / `float` / `double`
- `long` → `float` / `double`（数值过大时可能丢失低位）
- `float` → `double`
- `double` → `float`（可能丢失精度）

```xfawa
int a = 10
double b = a        // 10.0
float c = 3.5
double d = c        // 3.5
long e = 3
double f = e        // 3.0
```

### 浮点数转整数

浮点数转整数采用向零截断，不会四舍五入：

```xfawa
int a = 1.9     // 1
int b = -1.9    // -1
long c = 2.75   // 2
```

### 整数除法与浮点除法

```xfawa
print(7 / 2)       // 3
print(7 / 2.0)     // 3.500000
double x = 7
print(x / 2)       // 3.500000
double y = 1 / 2   // 0.0：先做整数除法，再转换为 double
```

### 布尔与数值

- `bool` 参与数值运算时按 0 / 1 处理（`true + true` 结果为 2）
- 数值可以直接作为条件：`0` / `0.0` 为假，其他值为真
- 条件中也可以使用 `&&`、`||`、`!`

### 双精度运算

只要表达式中有一侧是 `double`，整个表达式都会按双精度计算：

```xfawa
double x = 1.5
print(x + 1)        // 2.500000
print(x * 2)        // 3.000000
print(-x)           // -1.500000
print(x > 1.0)      // 1
```

### 显式转换函数

`int(x)` / `long(x)` / `float(x)` / `double(x)` / `bool(x)` / `string(x)` 可在任意表达式中使用：

```xfawa
int a = int(3.9)        // 3（向零截断）
long b = long(7)        // 7
string s = string(42)   // "42"
auto n = int("99")      // 99（字符串按目标类型解析，失败退出）
```

`long` 转 `int` 超出 32 位范围会崩溃；`string` 转数值的规则与 `input()` 相同。声明变量时转换类型必须与声明类型一致（`auto` 直接采用转换类型）。详见[内置函数](./Builtins.md)。

---

## 完整示例

```xfawa
#types_demo {
    fn main() {
        int integer = 42
        float decimal = 3.14159
        double precise = 2.7182818284
        bool flag = true
        
        print("Integer:")
        print(integer)
        
        print("Float:")
        print(decimal)
        
        print("Double:")
        print(precise)
        
        print("Boolean:")
        print(flag)
        
        int arr = [1, 2, 3, 4, 5]
        print("Array first element:")
        print(arr[0])
        
        int range = [1...10]
        print("Range array random element:")
        print(rnd(range))
    }
}
```

---

## 相关文档

- [数据类型高阶用法](./advanced/DataTypesAdvanced.md)
- [基础语法](./BasicSyntax.md)
- [运算符](./Operators.md)
- [内置函数](./Builtins.md)
- [输入函数](./InputFunction.md)
- [常见错误](./CommonErrors.md)
