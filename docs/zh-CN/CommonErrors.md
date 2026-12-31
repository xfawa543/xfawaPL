# 常见错误 (Common Errors)

本文档汇总 xfawaPL 编译与运行中最常见的错误，给出**真实报错信息**、原因分析和修正写法。

> 提示：xfawaPL 会把词法、语法、语义以及 LLVM 代码生成/校验阶段的错误统一标记为 `[error:syntax]`，所以看到底层 LLVM 信息（例如 `Integer arithmetic operators only work with integral types!`）时，通常说明**操作数类型或数量用错了**，而不是语法写错了。

---

## 一、语法与解析错误

### 1. 条件里把 `==` 写成了 `=`

```xfawa
#demo {
    fn main() {
        int a = 1
        if a = 1 {
            print("yes")
        }
    }
}
```

报错：

```
[error:syntax] Unexpected token: = = (4:15) at line 4
[error:syntax] Failed to parse function in module 'demo' at token: number 1 (4:17) at line 4
```

**原因**：`=` 是赋值运算符，只能作为独立语句使用，不能出现在表达式或条件中；比较必须用 `==`。

**修正**：

```xfawa
if a == 1 {
    print("yes")
}
```

---

### 2. 括号 / 花括号不配对

缺少模块结尾的 `}`：

```
[error:syntax] Expected '}' to close module at line 5
```

字符串或表达式未闭合时，常见：

```
[error:syntax] Expected ')' after print argument at line 6
[error:syntax] Failed to parse function in module 'demo' at token: EOF  (6:1) at line 6
```

**原因**：括号、花括号必须成对；字符串缺少收尾的 `"` 会一直吞到文件末尾，导致后续所有代码都被当成字符串内容。

**修正**：按报错行号检查括号配对，尤其是 `if` / `else` / `fn` 的结尾。

---

### 3. `return` 后面缺少返回值

```xfawa
#demo {
    fn f() {
        return
    }
    fn main() {
        print(f())
    }
}
```

报错：

```
[error:syntax] Expected expression, got: } } (4:6) at line 4
```

**原因**：`return` 后必须跟一个表达式。xfawaPL 不支持无返回值的 `return`。

**修正**：`return 0`，或者直接删掉这条 `return`。

> 注意：函数缺少 `return` 不会报错，调用时默认返回 `0`；需要返回值时请显式写出。

---

### 4. 类型名写错

```xfawa
#demo {
    fn main() {
        integer x = 1
        print(x)
    }
}
```

报错：

```
[error:syntax] Expected '=' after variable name at line 3
```

**原因**：`integer` 不是类型关键字，被当成变量名；解析器接着期待 `=`，却遇到了 `x`。

**修正**：xfawaPL 只有以下类型关键字：

| 类型 | 说明 |
|------|------|
| `int` | 32 位有符号整数 |
| `long` | 64 位有符号整数 |
| `float` | 单精度浮点数 |
| `double` | 双精度浮点数 |
| `bool` | 布尔值 |
| `string` | 字符串 |

---

### 5. `print` 用逗号分隔多个值

```xfawa
#demo {
    fn main() {
        print(1, 2)
    }
}
```

报错：

```
[error:syntax] Expected output box identifier after ',' in print statement at line 3
```

**原因**：`print` 的第二参数不是"第二个要打印的值"，而是窗口中的输出框 ID（见 `print(value, box_id)`）。控制台打印只接受一个参数。

**修正**：用 `+` 拼接（字符串与数字会自动转换）：

```xfawa
print("a=" + 1)      // 输出：a=1
print("pi=" + 3.5)   // 输出：pi=3.5
```

---

## 二、运算符与数值类型

### 6. 浮点字面量是单精度（`double` 也有"0.1 问题"）

```xfawa
double d = 0.1
print(d)                 // 0.100000
print(d * 10 == 1.0)     // 0
```

这不会报错，但结果违反直觉。

**原因**：浮点字面量（如 `0.1`）先按 `float`（单精度，约 7 位有效数字）解析，赋给 `double` 时再扩展为双精度，于是 `d` 实际是 `0.100000001490116...`，`d * 10` 并不严格等于 `1.0`。

**修正**：

- 浮点数不要用 `==` 直接比较，改用容差：

```xfawa
double diff = d * 10 - 1.0
if (diff < 0.000001 && diff > -0.000001) {
    print("close enough")
}
```

- 需要精确十进制时改用整数运算（例如金额以"分"为单位）。
- 负浮点数可以直接写：`print(-1.5)`、`print(-x)` 都会得到 `-1.500000`（一元负号在 1.0.0-a.18-rc2 起支持浮点）。

---

### 7. 科学计数法

科学计数法自 1.0.0-a.18-rc2 起被支持，但**必须紧跟数字**：

```xfawa
float a = 1.5e10     // ✓
double b = 2.5e-3    // ✓
float c = 1.5 e10    // ✗ e 前有空格，被拆成两个表达式
```

**原因**：词法分析在数字后遇到 `e`/`E` 且后面是数字（或正负号+数字）时才合并为科学计数法；`e` 前有空格会被拆成数字和标识符 `e10`，而 `e10` 会被当成新的隐式变量名——现在这会直接报"变量必须声明类型"的语法错误。

---

### 8. 混淆整数除法与浮点除法

这不会报错，但结果常常出乎意料。`/` 和 `%` 的语义由**操作数类型**决定：

| 表达式 | 结果 | 说明 |
|--------|------|------|
| `7 / 2` | `3` | 整数除法，向零截断 |
| `-7 / 2` | `-3` | 同样向零截断 |
| `7 / 2.0` | `3.500000` | 有一侧是浮点，按浮点除法 |
| `7.5 % 2.0` | `1.500000` | 浮点取模（fmod） |

**修正**：需要小数结果时，至少让一个操作数是浮点：

```xfawa
int a = 7
int b = 2
print(a / b)        // 3
print(a / (b * 1.0)) // 3.500000
```

---

### 9. 数组参与算术运算

```xfawa
int a = [1...3]
int b = [1...3]
print(a * b)
```

报错：

```
[error:syntax] Integer arithmetic operators only work with integral types!
  %multmp = mul ptr %a7, %b8
```

**原因**：`[1...3]` 是数组，数组变量在底层是指针。xfawaPL **没有逐元素运算**，`+ - * / %` 只对数值标量有效（字符串的 `+` 是唯一特例，用于拼接）。

**修正**：按下标逐个计算：

```xfawa
int a = [1...3]
int b = [1...3]
int i = 0
while (i < 3) {
    print(a[i] * b[i])
    i = i + 1
}
```

---

## 三、变量、数组与函数

### 10. 数组的元素类型由声明决定

```xfawa
float a = [1...3]
print(a[0])      // 1.000000
double b = [1...3]
print(b[2])      // 3.000000
```

从 1.0.0-a.18-rc2 起，左侧声明决定元素类型：整数范围赋给 `float` / `double` 数组时，元素会转换成 `1.0`、`2.0`……不再是把同一块内存按浮点位重解释出的垃圾值。

**注意**：省略类型时，含小数的数组默认为 `float`。需要 `double` 元素时请显式写类型：

```xfawa
double arr = [1.5, 2.25]
print(arr[1])    // 2.250000
```

---

### 11. 把整数除法的结果赋给浮点变量

```xfawa
double y = 1 / 2
print(y)        // 0.000000
```

**原因**：`1 / 2` 两侧都是 `int`，先按整数除法得到 `0`，再提升为 `double`。类型转换本身（`int` ↔ `float` ↔ `double`）从 1.0.0-a.18-rc2 起是真正的数值转换：`int a = 1.5` 得 `1`（向零截断），`float b = 10` 得 `10.000000`。

**修正**：让除法至少有一侧是浮点：

```xfawa
double y = 1.0 / 2
print(y)        // 0.500000
```

- 需要小数结果时，把变量声明为 `float` / `double`，并在计算中使用浮点字面量。
- 浮点转整数是向零截断：`int a = 1.9` 得 `1`，`int b = -1.9` 得 `-1`，不会四舍五入。

---

### 12. 使用未声明或拼错的变量

```xfawa
print(nosuchvar)
```

报错：

```
[error:syntax] Undefined variable: nosuchvar
```

**原因**：变量没有声明（或拼写有误）。从 1.0.0-a.18-rc2 起这类错误会让编译直接失败，不再静默跳过。

**修正**：先声明再使用（`auto v = ...` 或显式类型）；检查拼写和大小写。

---

### 13. 重复声明同名变量（静默覆盖）

```xfawa
int a = 1
int a = 2
print(a)    // 2
```

**原因**：同名声明会复用同一个栈槽位，相当于覆盖赋值，不会报错。

**修正**：需要重新赋值时用 `a = 2`；需要多个值就用不同名字。

---

### 14. 不写类型直接声明变量（语法错误）

```xfawa
#demo {
    fn main() {
        x = 1
        print(x)
    }
}
```

报错：

```
[error:syntax] Variable 'x' is used without a type declaration. Declare it first, e.g. 'auto x = ...' or 'int x = ...' at line 4
```

**原因**：从 1.0.0-a.18-rc2 起，变量声明必须写出类型或使用 `auto`，不再支持隐式声明（旧版会按 `int` 隐式声明并给出警告）。

**修正**：

```xfawa
auto x = 1      // 让编译器按初始值推导类型
int x = 1       // 或显式声明
```

已声明的变量之后可以直接重新赋值（`x = 2`），无需再写类型。

---

### 15. 调用未定义的函数

```xfawa
#demo {
    fn main() {
        foo(1)
    }
}
```

报错：

```
[error:syntax] Undefined function: foo at line 3
```

**原因**：函数名拼错、未定义，或跨模块调用时被调用模块尚未解析（模块按从上到下顺序解析）。

**修正**：检查函数名；同模块内可以先调用后定义，跨模块时请确保提供该函数的模块在调用者之前。

---

### 16. 参数个数不匹配

```xfawa
fn add(a, b) {
    return a + b
}
fn main() {
    print(add(1))
}
```

报错：

```
[error:syntax] Incorrect number of arguments passed to called function!
  %0 = call i64 @"demo:add"(i64 1)
```

**原因**：实参数量与形参数量不一致，生成了非法的函数调用 IR，被 LLVM 校验拦下。

**修正**：`print(add(1, 2))`。

---

### 17. 缺少 `main` 函数

```
[error:syntax] No entry point found. Define main().
```

**原因**：每个程序都必须有一个 `main` 作为入口。

**修正**：在某个代码块中定义 `fn main() { ... }`。

---

### 18. 用浮点数做数组下标（会被截断）

```xfawa
int a = [10, 20, 30]
print(a[1.5])    // 20：下标 1.5 向零截断为 1
print(a[0.9])    // 10：下标 0.9 截断为 0
```

这不会报错，但很容易算错位置。

**原因**：浮点下标会被自动截断为整数（向零取整）后再访问数组。

**修正**：下标一律用整数变量或整数字面量，保证意图清晰：

```xfawa
int i = 1
print(a[i])      // 20
```

---

## 四、运行时陷阱

### 19. 整数除以 0

```xfawa
int z = 0
print(1 / z)
```

- 使用默认优化（`-O2`）时，常量除零可能被编译器折叠，实测输出 `0`（未定义行为）；
- 使用 `-O0` 或除数在运行时才确定时，进程会因硬件异常直接崩溃，退出码为 `-1073741676`（十六进制 `0xC0000094`，`STATUS_INTEGER_DIVIDE_BY_ZERO`）。

**修正**：除法前先判断除数：

```xfawa
if z != 0 {
    print(1 / z)
} else {
    print("division by zero")
}
```

---

### 20. 数组越界

```xfawa
int a = [1...3]
print(a[10])
```

编译通过，运行输出 `0`（读到数组之外的内存，内容不确定，也可能崩溃）。

**原因**：数组访问没有边界检查。

**修正**：用 `for-in` 遍历，或自己维护下标范围：

```xfawa
int a = [1...3]
for item in a {
    print(item)
}
```

---

### 21. `break` 写在循环外

```xfawa
fn main() {
    break
}
```

编译通过、正常退出，什么也不做。

**原因**：`break` 在循环外不会报错，只是一个空操作。

**修正**：确认 `break` 位于 `while` / `for` 内部；需要提前结束函数请用 `return`。

---

## 五、报错速查表

| 现象 / 报错 | 可能原因 | 处理 |
|-------------|----------|------|
| `Unexpected token: = =` | 条件里用了赋值 `=` | 改成 `==` |
| `Integer arithmetic operators only work with integral types!` | 数组/指针参与 `- * / %`、参数个数或类型不对 | 检查操作数是否为标量数值 |
| `Expected '}' to close module` | 花括号不配对 | 检查 `fn` / `if` / `else` 结尾 |
| `Expected expression, got: } }` | `return` 后没有值 | 写 `return 0` 或删除 |
| `Expected output box identifier after ','` | `print` 传了多个值 | 用 `+` 拼接 |
| `Undefined function: xxx` | 函数未定义、拼错或跨模块顺序问题 | 检查定义与模块顺序 |
| `Incorrect number of arguments ...` | 实参与形参数量不一致 | 补齐参数 |
| `No entry point found` | 缺少 `main` | 定义 `fn main()` |
| `Undefined variable: xxx` | 变量未声明或拼错 | 先声明（`auto` / 显式类型）再使用 |
| `Variable 'x' is used without a type declaration` | 不写类型直接声明（旧隐式声明） | 用 `auto x = ...` 或 `int x = ...` 声明 |
| 小数被截断成整数 | 浮点值赋给了 `int` / `long`（向零截断） | 需要小数就用 `float` / `double` 接收 |
| `double` 比较结果和预期差一点 | 字面量按 `float` 解析、浮点不能用 `==` 精确比较 | 见第 6 条，用容差比较 |
| 整数除法结果总是整数 | 两侧都是 `int`（如 `1 / 2`） | 至少让一侧是浮点，见第 11 条 |
| 退出码 `0xC0000094` | 整数除以 0 | 除法前判断除数 |

---

## 六、排错小技巧

1. **先修第一条错误**：解析错误会导致后续错误成串出现，后面的信息往往只是连带反应。
2. **用 `-O0` 复现**：优化可能把未定义行为（如除零）折叠掉，调试时关闭优化更容易暴露问题。
3. **用 `--emit-llvm` 查看 IR**：类型问题在 `.ll` 文件里一目了然（例如 `mul ptr` 说明拿指针做了乘法）。
4. **`[error:syntax]` 不只代表语法错**：代码生成和 LLVM 校验错误也使用这个前缀，重点关注后续的英文说明和 IR 片段。
5. **`-k` 保留中间文件**、`-d` 输出调试信息，便于定位编译流程中的问题。

---

## 相关文档

- [运算符](./Operators.md)
- [数据类型](./DataTypes.md)
- [控制流](./ControlFlow.md)
- [内置函数](./Builtins.md)
- [基础语法](./BasicSyntax.md)
