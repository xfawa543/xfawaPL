# 运算符 (Operators)

本文档介绍 xfawaPL 支持的各种运算符。

---

## 算术运算符

| 运算符 | 说明 | 示例 | 结果 |
|--------|------|------|------|
| `+` | 加法 | `5 + 3` | `8` |
| `-` | 减法 | `5 - 3` | `2` |
| `*` | 乘法 | `5 * 3` | `15` |
| `/` | 除法 | `6 / 2` | `3` |
| `%` | 取模 | `7 % 3` | `1` |

### 示例

```xfawa
#arithmetic {
    fn main() {
        int a = 10
        int b = 3
        
        print(a + b)    // 输出：13
        print(a - b)    // 输出：7
        print(a * b)    // 输出：30
        print(a / b)    // 输出：3
        print(a % b)    // 输出：1
    }
}
```

---

## 比较运算符

| 运算符 | 说明 | 示例 | 结果 |
|--------|------|------|------|
| `==` | 等于 | `5 == 5` | `true` |
| `!=` | 不等于 | `5 != 3` | `true` |
| `<` | 小于 | `3 < 5` | `true` |
| `<=` | 小于等于 | `3 <= 3` | `true` |
| `>` | 大于 | `5 > 3` | `true` |
| `>=` | 大于等于 | `5 >= 5` | `true` |

### 示例

```xfawa
#comparison {
    fn main() {
        int a = 10
        int b = 20
        
        print(a == b)   // 输出：false
        print(a != b)   // 输出：true
        print(a < b)    // 输出：true
        print(a <= b)   // 输出：true
        print(a > b)    // 输出：false
        print(a >= b)   // 输出：false
    }
}
```

---

## 逻辑运算符

| 运算符 | 说明 | 示例 | 结果 |
|--------|------|------|------|
| `&&` | 逻辑与 | `true && false` | `false` |
| `\|\|` | 逻辑或 | `true \|\| false` | `true` |
| `!` | 逻辑非 | `!true` | `false` |

### 示例

```xfawa
#logical {
    fn main() {
        bool a = true
        bool b = false
        
        print(a && b)   // 输出：false
        print(a || b)   // 输出：true
        print(!a)       // 输出：false
        print(!b)       // 输出：true
    }
}
```

### 组合条件

```xfawa
#short_circuit {
    fn main() {
        int age = 20
        bool hasTicket = true
        bool isAdmin = false
        
        // && 需要同时满足两个条件
        if age >= 18 && hasTicket {
            print("Allowed in")
        } else {
            print("Not allowed")
        }
        
        // || 满足任一条件即可
        if isAdmin || age >= 18 {
            print("Has access")
        }
    }
}
```

> 注意：xfawa 采用短路求值。对 `a && b`，若 `a` 为 `false` 则不再求值 `b`；对 `a || b`，若 `a` 为 `true` 则不再求值 `b`。赋值语句（如 `x = 1`）只能作为独立语句，不能写在表达式内部。

---

## 赋值运算符

| 运算符 | 说明 | 示例 |
|--------|------|------|
| `=` | 赋值 | `a = 10` |
| `+=` | 加后赋值 | `a += 5`（等价 `a = a + 5`） |
| `-=` | 减后赋值 | `a -= 5` |
| `*=` | 乘后赋值 | `a *= 2` |
| `/=` | 除后赋值 | `a /= 3`（除法语义随类型） |
| `++` | 自增 | `x++`（后缀，值为旧值）/ `++x`（前缀，值为新值） |
| `--` | 自减 | `x--` / `--x` |

### 示例

```xfawa
#assignment {
    fn main() {
        int a = 10
        int b = a
        print(b)    // 输出：10
        
        a += 5      // 15
        a -= 3      // 12
        a *= 2      // 24
        a /= 4      // 6
        
        a++         // 7
        ++a         // 8
        print(a++)  // 输出 8（后缀：先用旧值），a 变为 9
        print(a)    // 9
        
        int arr = [1...5]
        arr[2] += 10    // 数组元素同样支持
        arr[0]++
        print(arr[0])   // 2
        print(arr[2])   // 13
    }
}
```

> 自增/自减可用于语句和任意表达式；`++` / `--` 优先级最高、从左到右绑定，副作用次序确定（`x++ + x++` 从左到右求值，不是未定义行为）。

---

## 范围运算符

| 运算符 | 说明 | 示例 |
|--------|------|------|
| `...` | 范围 | `[1...10]` |

### 示例

```xfawa
#range {
    fn main() {
        int arr = [1...10]      // 创建 1 到 10 的数组
        for i in arr {
            print(i)
        }
    }
}
```

---

## 运算符优先级

从高到低：

1. `++`, `--`（自增、自减，从左到右绑定）
2. `!` (逻辑非)
3. `*`, `/`, `%` (乘法、除法、取模)
4. `+`, `-` (加法、减法)
5. `<`, `<=`, `>`, `>=` (比较)
6. `==`, `!=` (相等比较)
7. `&&` (逻辑与)
8. `||` (逻辑或)
9. `=`, `+=`, `-=`, `*=`, `/=` (赋值)

### 示例

```xfawa
#precedence {
    fn main() {
        int a = 2 + 3 * 4       // 先乘后加，结果：14
        int b = (2 + 3) * 4     // 括号优先，结果：20
        
        bool c = true && false || true   // && 优先于 ||，结果：true
        bool d = true && (false || true) // 括号优先，结果：true
        
        print(a)
        print(b)
        print(c)
        print(d)
    }
}
```

---

## 完整示例

```xfawa
#operators_demo {
    fn main() {
        int a = 15
        int b = 4
        
        print("算术运算:")
        print(a + b)
        print(a - b)
        print(a * b)
        print(a / b)
        print(a % b)
        
        print("比较运算:")
        print(a > b)
        print(a < b)
        print(a == b)
        
        print("逻辑运算:")
        print(true && false)
        print(true || false)
        print(!true)
        
        print("范围运算:")
        int range = [1...5]
        for i in range {
            print(i)
        }
    }
}
```

---

## 相关文档

- [运算符高阶用法](./advanced/OperatorsAdvanced.md)
- [数据类型](./DataTypes.md)
- [控制流](./ControlFlow.md)
- [常见错误](./CommonErrors.md)
