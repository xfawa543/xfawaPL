# Operators

This document introduces the operators supported by xfawaPL.

---

## Arithmetic Operators

| Operator | Description | Example | Result |
|----------|-------------|---------|--------|
| `+` | Addition | `5 + 3` | `8` |
| `-` | Subtraction | `5 - 3` | `2` |
| `*` | Multiplication | `5 * 3` | `15` |
| `/` | Division | `6 / 2` | `3` |
| `%` | Modulo | `7 % 3` | `1` |

### Example

```xfawa
#arithmetic {
    fn main() {
        int a = 10
        int b = 3
        
        print(a + b)    // Output: 13
        print(a - b)    // Output: 7
        print(a * b)    // Output: 30
        print(a / b)    // Output: 3
        print(a % b)    // Output: 1
    }
}
```

---

## Comparison Operators

| Operator | Description | Example | Result |
|----------|-------------|---------|--------|
| `==` | Equal | `5 == 5` | `true` |
| `!=` | Not equal | `5 != 3` | `true` |
| `<` | Less than | `3 < 5` | `true` |
| `<=` | Less than or equal | `3 <= 3` | `true` |
| `>` | Greater than | `5 > 3` | `true` |
| `>=` | Greater than or equal | `5 >= 5` | `true` |

### Example

```xfawa
#comparison {
    fn main() {
        int a = 10
        int b = 20
        
        print(a == b)   // Output: false
        print(a != b)   // Output: true
        print(a < b)    // Output: true
        print(a <= b)   // Output: true
        print(a > b)    // Output: false
        print(a >= b)   // Output: false
    }
}
```

---

## Logical Operators

| Operator | Description | Example | Result |
|----------|-------------|---------|--------|
| `&&` | Logical AND | `true && false` | `false` |
| `\|\|` | Logical OR | `true \|\| false` | `true` |
| `!` | Logical NOT | `!true` | `false` |

### Example

```xfawa
#logical {
    fn main() {
        bool a = true
        bool b = false
        
        print(a && b)   // Output: false
        print(a || b)   // Output: true
        print(!a)       // Output: false
        print(!b)       // Output: true
    }
}
```

---

## Range Operator

| Operator | Description | Example |
|----------|-------------|---------|
| `...` | Range | `[1...10]` |

### Example

```xfawa
#range {
    fn main() {
        int arr = [1...10]      // Create array from 1 to 10
        for i in arr {
            print(i)
        }
    }
}
```

---

## Assignment Operators

| Operator | Description | Example |
|----------|-------------|---------|
| `=` | Assignment | `a = 10` |
| `+=` | Add and assign | `a += 5` (same as `a = a + 5`) |
| `-=` | Subtract and assign | `a -= 5` |
| `*=` | Multiply and assign | `a *= 2` |
| `/=` | Divide and assign | `a /= 3` (division semantics follow the type) |
| `++` | Increment | `x++` (postfix, old value) / `++x` (prefix, new value) |
| `--` | Decrement | `x--` / `--x` |

### Example

```xfawa
#assignment {
    fn main() {
        int a = 10
        int b = a
        print(b)    // prints: 10
        
        a += 5      // 15
        a -= 3      // 12
        a *= 2      // 24
        a /= 4      // 6
        
        a++         // 7
        ++a         // 8
        print(a++)  // prints 8 (postfix: old value first), a becomes 9
        print(a)    // 9
        
        int arr = [1...5]
        arr[2] += 10    // array elements work too
        arr[0]++
        print(arr[0])   // 2
        print(arr[2])   // 13
    }
}
```

> Increment/decrement work as statements and inside any expression; `++` / `--` bind tightest left-to-right and the side-effect order is defined (`x++ + x++` evaluates left to right — not undefined behavior).

---

## Operator Precedence

From highest to lowest:

1. `++`, `--` (increment, decrement, bound left to right)
2. `!` (Logical NOT)
3. `*`, `/`, `%` (Multiplication, Division, Modulo)
4. `+`, `-` (Addition, Subtraction)
5. `<`, `<=`, `>`, `>=` (Comparison)
6. `==`, `!=` (Equality)
7. `&&` (Logical AND)
8. `||` (Logical OR)
9. `=`, `+=`, `-=`, `*=`, `/=` (Assignment)

---

## Related Documents

- [Operators Advanced](./advanced/OperatorsAdvanced.md)
- [Data Types](./DataTypes.md)
- [Control Flow](./ControlFlow.md)
- [Common Errors](./CommonErrors.md)
