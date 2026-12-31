# 控制流 (Control Flow)

本文档介绍 xfawaPL 的控制流语句。

---

## 条件语句 (if/else)

### 基本 if 语句

```xfawa
if condition {
    // 条件为真时执行
}
```

### if-else 语句

```xfawa
if condition {
    // 条件为真时执行
}
else {
    // 条件为假时执行
}
```

### if-else if-else 链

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

### 嵌套条件

```xfawa
int a = 10
int b = 20

if a > 0 {
    if b > 0 {
        print("a 和 b 都是正数")
    }
    else {
        print("a 是正数，b 不是")
    }
}
else {
    print("a 不是正数")
}
```

### 复杂条件

```xfawa
int age = 25
bool hasLicense = true

if age >= 18 && hasLicense {
    print("可以驾驶")
}
else {
    print("不能驾驶")
}
```

---

## 循环语句

### while 循环

```xfawa
int i = 0
while (i < 10) {
    print(i)
    i = i + 1
}
```

#### while 循环示例

```xfawa
#while_demo {
    fn main() {
        int count = 0
        int sum = 0
        
        while (count <= 100) {
            sum = sum + count
            count = count + 1
        }
        
        print("1到100的和:")
        print(sum)
    }
}
```

### for-in 循环

#### 遍历数组

```xfawa
int arr = [1, 2, 3, 4, 5]
for item in arr {
    print(item)
}
```

#### 遍历范围

```xfawa
for i in [1...10] {
    print(i)
}
```

#### for-in 循环示例

```xfawa
#for_demo {
    fn main() {
        int numbers = [10, 20, 30, 40, 50]
        
        print("遍历数组:")
        for num in numbers {
            print(num)
        }
        
        print("遍历范围:")
        for i in [1...5] {
            print(i)
        }
    }
}
```

---

## for 循环（C 风格）

`for (初始; 条件; 步进)` 三段式循环，与 C 的 for 相同；三段都可以省略（`for (;;) {}` 为死循环）。

```xfawa
#classic_for {
    fn main() {
        for (int i = 0; i < 5; i++) {
            print(i)          // 0 1 2 3 4
        }
        
        int total = 0
        for (int i = 1; i <= 100; i += 1) {
            total += i        // 复合赋值：total = total + i
        }
        print(total)          // 5050
        
        int arr = [1...5]
        for (int i = 0; i < 5; i++) {
            arr[i] *= 2       // 数组元素赋值与复合赋值
        }
        print(arr[4])         // 10
        
        for (;;) {            // 死循环，必须用 break 跳出
            break
        }
    }
}
```

要点：

- `continue` 跳到步进段（先执行 `i++` 再判条件，与 C 一致）；`break` 直接跳出。
- init 里声明的变量在循环结束后仍然可见。
- 循环变量用 `++` / `--` / `+=` / `-=` / `*=` / `/=` 步进均可。

---

## continue 语句

`continue` 跳过本轮循环剩余的语句，直接进入下一轮（`while` / `for` / `for-in` / `loop` 均可用）。

```xfawa
#continue_demo {
    fn main() {
        int i = 0
        int evens = 0
        while (i < 10) {
            i = i + 1
            if i % 2 == 1 {
                continue      // 跳过奇数
            }
            evens = evens + 1
        }
        print(evens)          // 5
    }
}
```

---

## break 语句

`break` 用于跳出循环。

### 示例

```xfawa
#break_demo {
    fn main() {
        int i = 0
        while (i < 100) {
            if i == 5 {
                break    // 当 i 等于 5 时跳出循环
            }
            print(i)
            i = i + 1
        }
        print("循环结束")
    }
}
```

### 在 for-in 中使用 break

```xfawa
#for_break {
    fn main() {
        int arr = [1, 2, 3, 4, 5, 6, 7, 8, 9, 10]
        
        for num in arr {
            if num == 5 {
                break
            }
            print(num)
        }
    }
}
```

---

## return 语句

`return` 用于从函数返回值。

### 无返回值

```xfawa
fn greet(name) {
    print("Hello, " + name)
    return
}
```

### 有返回值

```xfawa
fn add(a, b) {
    return a + b
}

fn multiply(a, b) {
    return a * b
}
```

### 示例

```xfawa
#return_demo {
    fn main() {
        int result = add(10, 20)
        print(result)    // 输出：30
        
        int product = multiply(5, 6)
        print(product)   // 输出：30
    }
    
    fn add(a, b) {
        return a + b
    }
    
    fn multiply(a, b) {
        return a * b
    }
}
```

---

## 相关文档

- [控制流高阶用法](./advanced/ControlFlowAdvanced.md)
- [运算符](./Operators.md)
- [内置函数](./Builtins.md)
