# 语法速查表 (Quick Reference)

一页看完 xfawaPL 的全部常用语法。每条都可以直接复制运行。

> 语言作者本人写程序时也天天打开这一页，C 程序员桌上也贴着 ASCII 表。

---

## 0. 程序骨架

```xfawa
#my_app {
    fn main() {
        print("Hello!")
    }
}
```

- `#名字 { ... }` 是模块；`fn main()` 是入口，必须有。
- 语句不写分号，一行一条。
- `//` 单行注释，`/* ... */` 块注释。

---

## 1. 变量：必须声明类型

```xfawa
int a = 1
long b = 3000000000
float c = 3.14
double d = 3.1415926535
bool e = true
string s = "hello"

auto x = 1          // auto 推导：int / long / float / double / bool / string
auto y = 2.5 * f    // 跟随表达式 → double

x = 2               // 已声明的变量直接重新赋值
```

> ⚠️ `x = 1`（不写类型）是**语法错误**。声明必须写类型或 `auto`。

---

## 2. 输入 input

```xfawa
string name = input("名字: ")   // 带提示（类似 Python）
int n = int(input("数字: "))    // 按整数解析
int m = int.input("编号: ")     // 等价 int(input("编号: "))
auto raw = input()              // auto 推导为 string
double h = double.input("身高: ")
bool ok = bool.input("是否(y=true): ")   // 只认 true/false/1/0
```

数值解析规则：忽略前后空白；非数字（`abc`、`12abc`、空行）→ 打印 `[input error]` 并**退出**；超出范围（`int` 收 `2147483648`）→ **崩溃**；`int` 边界 `2147483647` / `-2147483648` 合法。

---

## 3. 输出 print

```xfawa
print("文本")
print(42)                     // 整数
print(3.14)                   // 浮点，输出 3.140000
print(true)                   // 输出 1
print("a=" + 1)               // 字符串拼接，数字自动转换 → a=1
print("v=" + string(2.5))     // 显式转换 → v=2.500000
```

---

## 4. 运算符

| 类别 | 运算符 | 备注 |
|------|--------|------|
| 算术 | `+ - * / %` | `7/2=3`（整数除法），`7/2.0=3.5` |
| 比较 | `== != < <= > >=` | 字符串 `==` / `!=` 按内容比较（strcmp） |
| 逻辑 | `&& \|\| !` | 短路求值 |
| 取负 | `-x` | 浮点整数都支持 |

```xfawa
double sq = 1.5 * 1.5
int odd = 7 % 2          // 1
double mod = 7.5 % 2.0   // 1.5（浮点取模）
```

---

## 5. 类型转换

```xfawa
int a = int(3.9)          // 3（向零截断）
long b = long(7)
double d = double("2.5")  // 字符串按目标类型解析
string s = string(42)     // "42"
string t = string(true)   // "true"
bool c = bool(5)          // true（非零）
```

> 声明时转换类型必须与声明类型一致：`int n = int(input())` ✓，`long n = int(input())` ✗。`auto` 跟随转换类型。

---

## 6. 数组

```xfawa
int arr = [1, 2, 3]           // 元素列表
double ds = [1.5, 2.5]        // double 数组
int rng = [1...100]           // 范围写法（int/long/float/double/bool 都支持）
print(arr[0])                 // 1
print(arr[-1])                // 3（负下标从尾数）
int sub = arr[0...2]          // 切片

arr[0] = 99                   // 元素赋值 ✓（下标支持负数回绕）
arr[-1] = 7                   // 等价 arr[2] = 7
ds[1] = 9.75                  // 类型自动转换（int→double 等）

for v in arr {                // 遍历
    print(v)
}
```

> 数组作为函数实参：`fn f(int[] arr)` / `fn f(int[3] arr)`（见第 7 节）。

---

## 7. 函数

```xfawa
#my_app {
    fn add(int a, int b) -> int {    // 参数必须标注类型；返回类型用 -> （可选）
        return a + b
    }

    fn half(double x) -> double {    // 实参按签名强转：half(3) → 1.5
        return x / 2
    }

    fn fact(int n) -> int {          // 递归 ✓
        int r = 1
        if (n > 1) { r = n * fact(n - 1) }
        return r
    }

    fn show(auto x) -> string {      // auto：按调用点实参推导类型（每个类型组合一个专属实例）
        return "值=" + string(x)
    }

    fn twice(auto x) -> auto {       // 返回类型也随实参推导
        return x + x
    }

    fn sum(int[] arr) -> int {       // 数组参数（引用传递，长度自动携带）
        int s = 0
        for v in arr { s = s + v }
        return s
    }

    fn main() {
        print(add(2, 3))
        print(half(3))
        print(show(42))
        print(twice(21))
        int a = [1...5]
        print(sum(a))
        print(len(a))                // 5
        print(len("hello"))          // 5
    }
}
```

> ⚠️ 旧写法 `fn add(a, b)`（不标注类型）已废除，是语法错误。返回类型 `-> T` 可省略（省略时按 `return` 推断），也可写 `-> auto`（随实参推导）。数组参数 `int[3] arr` 可带固定长度：只认前 3 个元素。

---

## 8. 控制流

```xfawa
if x > 0 { print("+") }
if (x > 0) { print("+") } else { print("-") }
if (x > 0) { ... } else if (x == 0) { ... } else { ... }

int i = 0
while (i < 10) {          // ⚠️ while 必须带括号
    i = i + 1
    if (i == 5) { break }     // break：跳出循环
    if (i % 2 == 1) { continue }  // continue：跳过本轮（for-in / for / loop 同样可用）
}

for (int i = 0; i < 10; i++) {   // C 风格 for（三段都可省略：for (;;) {}）
    total += i                    // continue 跳到 step；break 跳出
}

x++              // 自增（语句或表达式；x-- 同理）
++x              // 前缀形式：表达式的值是新值；x++ 的值是旧值
x += 5           // 复合赋值：x = x + 5（还有 -= *= /=）
x *= 2
arr[i]++         // 数组元素也能自增 / 复合赋值

print(sqrt(16.0))        // 4（数学包：sqrt pow abs floor ceil round sin cos tan min max PI）
print(1.5e10)            // 科学计数法 ✓

for item in arr { ... }   // for-in 遍历数组
for v in [1...10] { ... } // 遍历范围数组

loop {                    // 游戏循环（window 块内，每帧执行）
    ...
}
```

数值可以直接当条件：`0` / `0.0` 为假，其余为真。

---

## 9. 内置函数

```xfawa
rnd(1, 6)        // 随机整数
rnd(arr)         // 从数组随机取一个
len(s)           // 字符串长度（字节数）
len(arr)         // 数组元素个数

// 数学包（实参自动提升为 double；abs 对整数返回整数）
sqrt(x)   pow(b, e)   abs(x)   floor(x)   ceil(x)   round(x)
sin(x)    cos(x)      tan(x)
min(a, b) max(a, b)   PI
```

---

## 10. 常见坑速查

| 坑 | 现象 | 正确姿势 |
|----|------|----------|
| 不写类型声明 | 语法错误 | `auto x = ...` 或 `int x = ...` |
| `while cond {` | 语法错误 | `while (cond) {` |
| `fn add(a, b)` 不标参数类型 | 语法错误（已废除） | `fn add(int a, int b)` 或 `fn add(auto a, auto b)` |
| `int` 收 `2147483648` | 溢出崩溃 | 换 `long` |
| `print(a, b)` | 第二个参数是窗口输出框 ID | 拼接：`print(a + b)` |
| `double d = 0.1` 后 `d*10 == 1.0` | `0`（字面量是单精度） | 用容差比较 |
| 除零 | 崩溃 / 输出 0 | 除前判 `!= 0` |

> ⚠️ 数组参数内 `for-in` / `len(arr)` 可用；数组**作为实参传给无长度标注的 `auto` 参数**时长度未知，请用 `int[]` 标注。

---

## 11. 完整小例子

```xfawa
#guess {
    fn main() {
        int target = rnd(1, 100)
        int guess = 0
        int tries = 0
        while (guess != target) {
            guess = int(input("猜一个 1-100 的数: "))
            tries = tries + 1
            if (guess < target) {
                print("小了")
            } else if (guess > target) {
                print("大了")
            }
        }
        print("猜中了! 一共 " + string(tries) + " 次")
    }
}
```

---

## 相关文档

- [输入函数](./InputFunction.md) — input 的完整规则
- [数据类型](./DataTypes.md) — 类型范围与转换
- [控制流](./ControlFlow.md) — if / while / for-in 细节
- [常见错误](./CommonErrors.md) — 报错信息对照
