# Common Errors

This document lists the most common errors in xfawaPL, with the **actual diagnostics**, the cause, and the fix.

> Note: xfawaPL labels lexical, syntax, semantic, and LLVM codegen/verification errors all as `[error:syntax]`. Seeing low-level LLVM text (for example `Integer arithmetic operators only work with integral types!`) usually means the **operand types or counts are wrong**, not that the grammar is wrong.

---

## 1. Syntax and Parsing Errors

### 1.1 Using `=` instead of `==` in a condition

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

Diagnostics:

```
[error:syntax] Unexpected token: = = (4:15) at line 4
[error:syntax] Failed to parse function in module 'demo' at token: number 1 (4:17) at line 4
```

**Cause**: `=` is assignment and may only be used as a standalone statement. Comparisons require `==`.

**Fix**:

```xfawa
if a == 1 {
    print("yes")
}
```

---

### 1.2 Unbalanced parentheses / braces

Missing the module's closing `}`:

```
[error:syntax] Expected '}' to close module at line 5
```

Unterminated string or expression:

```
[error:syntax] Expected ')' after print argument at line 6
[error:syntax] Failed to parse function in module 'demo' at token: EOF  (6:1) at line 6
```

**Cause**: Braces and parentheses must be balanced. A string missing its closing `"` swallows the rest of the file, so all following code becomes string content.

**Fix**: Check the reported line and the closing braces of `fn`, `if`, and `else`.

---

### 1.3 `return` without a value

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

Diagnostic:

```
[error:syntax] Expected expression, got: } } (4:6) at line 4
```

**Cause**: `return` must be followed by an expression. Bare `return` is not supported.

**Fix**: Write `return 0`, or remove the `return`.

> Note: A function without `return` compiles fine and yields `0`; add an explicit `return` when a value matters.

---

### 1.4 Misspelled type name

```xfawa
#demo {
    fn main() {
        integer x = 1
        print(x)
    }
}
```

Diagnostic:

```
[error:syntax] Expected '=' after variable name at line 3
```

**Cause**: `integer` is not a type keyword, so it is parsed as a variable name; the parser then expects `=` but finds `x`.

**Fix**: xfawaPL only has these type keywords:

| Type | Description |
|------|-------------|
| `int` | 32-bit signed integer |
| `long` | 64-bit signed integer |
| `float` | single-precision float |
| `double` | double-precision float |
| `bool` | boolean |
| `string` | string |

---

### 1.5 Multiple values passed to `print` with commas

```xfawa
#demo {
    fn main() {
        print(1, 2)
    }
}
```

Diagnostic:

```
[error:syntax] Expected output box identifier after ',' in print statement at line 3
```

**Cause**: The second argument of `print` is not a second value; it is a window output-box ID (`print(value, box_id)`). Console output accepts one argument.

**Fix**: Concatenate with `+` (numbers are converted automatically):

```xfawa
print("a=" + 1)      // Output: a=1
print("pi=" + 3.5)   // Output: pi=3.5
```

---

## 2. Operators and Numeric Types

### 2.1 Float literals are single precision (the "0.1 problem" applies to `double` too)

```xfawa
double d = 0.1
print(d)                 // 0.100000
print(d * 10 == 1.0)     // 0
```

No error is reported, but the result defies intuition.

**Cause**: floating-point literals (such as `0.1`) are parsed as `float` (single precision, about 7 significant digits) and widened to double when assigned to a `double`. So `d` is really `0.100000001490116...`, and `d * 10` is not exactly `1.0`.

**Fix**:

- Never compare floats with `==`; use a tolerance instead:

```xfawa
double diff = d * 10 - 1.0
if (diff < 0.000001 && diff > -0.000001) {
    print("close enough")
}
```

- Use integer arithmetic when exact decimal values matter (for example, money in cents).
- Negative floats are fine: `print(-1.5)` and `print(-x)` both print `-1.500000` (unary minus on floats works since 1.0.0-a.18-rc2).

---

### 2.2 Scientific notation

Scientific notation is supported as of 1.0.0-a.18-rc2, but the `e`/`E` must **immediately follow the digits**:

```xfawa
float a = 1.5e10     // ✓
double b = 2.5e-3    // ✓
float c = 1.5 e10    // ✗ space before e splits it into two expressions
```

**Cause**: the lexer merges `e`/`E` into the number only when digits (or a sign followed by digits) come right after it; a space splits it into the number and the identifier `e10`, which is treated as a new variable name — this now reports the "variable must declare a type" syntax error.

---

### 2.3 Confusing integer and float division

No error is reported, but the result often surprises. The semantics of `/` and `%` depend on the **operand types**:

| Expression | Result | Notes |
|------------|--------|-------|
| `7 / 2` | `3` | Integer division, truncated toward zero |
| `-7 / 2` | `-3` | Also truncated toward zero |
| `7 / 2.0` | `3.500000` | One operand is float, so float division |
| `7.5 % 2.0` | `1.500000` | Float modulo (fmod) |

**Fix**: Make at least one operand a float when a fractional result is needed:

```xfawa
int a = 7
int b = 2
print(a / b)         // 3
print(a / (b * 1.0)) // 3.500000
```

---

### 2.4 Arithmetic on arrays

```xfawa
int a = [1...3]
int b = [1...3]
print(a * b)
```

Diagnostic:

```
[error:syntax] Integer arithmetic operators only work with integral types!
  %multmp = mul ptr %a7, %b8
```

**Cause**: `[1...3]` is an array, represented as a pointer. xfawaPL has **no element-wise operators**; `+ - * / %` only work on numeric scalars (string `+` is the only special case, for concatenation).

**Fix**: Operate element by element:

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

## 3. Variables, Arrays and Functions

### 3.1 The declared type decides the array element type

```xfawa
float a = [1...3]
print(a[0])      // 1.000000
double b = [1...3]
print(b[2])      // 3.000000
```

Since 1.0.0-a.18-rc2 the declaration drives the element type: integer ranges assigned to `float` / `double` arrays are converted to `1.0`, `2.0`, ... instead of being reinterpreted as garbage bits.

**Note**: when the type is omitted, arrays containing decimals default to `float`. Write the type explicitly when you need `double` elements:

```xfawa
double arr = [1.5, 2.25]
print(arr[1])    // 2.250000
```

---

### 3.2 Assigning an integer division result to a float variable

```xfawa
double y = 1 / 2
print(y)        // 0.000000
```

**Cause**: both operands of `1 / 2` are `int`, so integer division runs first and yields `0`, which is then promoted to `double`. The numeric conversions themselves (`int` ↔ `float` ↔ `double`) are real value conversions since 1.0.0-a.18-rc2: `int a = 1.5` yields `1` (truncated toward zero) and `float b = 10` yields `10.000000`.

**Fix**: make at least one operand a float:

```xfawa
double y = 1.0 / 2
print(y)        // 0.500000
```

- Declare `float` / `double` variables when you need fractional results and use float literals in the computation.
- Float-to-integer conversion truncates toward zero: `int a = 1.9` yields `1`, `int b = -1.9` yields `-1`; there is no rounding.

---

### 3.3 Using an undeclared or misspelled variable

```xfawa
print(nosuchvar)
```

Diagnostic:

```
[error:syntax] Undefined variable: nosuchvar
```

**Cause**: the variable was never declared (or is misspelled). Since 1.0.0-a.18-rc2 this fails the compilation instead of being silently skipped.

**Fix**: declare before use (`auto v = ...` or an explicit type); check spelling and case.

---

### 3.4 Redeclaring the same variable (silent overwrite)

```xfawa
int a = 1
int a = 2
print(a)    // 2
```

**Cause**: A redeclaration reuses the same stack slot, acting as an overwrite. No diagnostic is produced.

**Fix**: Use `a = 2` for reassignment; use distinct names for distinct values.

---

### 3.5 Declaring a variable without a type (syntax error)

```xfawa
#demo {
    fn main() {
        x = 1
        print(x)
    }
}
```

Diagnostic:

```
[error:syntax] Variable 'x' is used without a type declaration. Declare it first, e.g. 'auto x = ...' or 'int x = ...' at line 4
```

**Cause**: since 1.0.0-a.18-rc2 every declaration must state a type or use `auto`; the old implicit declaration (which silently created an `int` with a warning) is gone.

**Fix**:

```xfawa
auto x = 1      // let the compiler infer the type from the initializer
int x = 1       // or declare explicitly
```

Declared variables can be reassigned directly afterwards (`x = 2`), without repeating the type.

---

### 3.6 Calling an undefined function

```xfawa
#demo {
    fn main() {
        foo(1)
    }
}
```

Diagnostic:

```
[error:syntax] Undefined function: foo at line 3
```

**Cause**: Misspelled or missing function, or a cross-module call whose module has not been parsed yet (modules are resolved top to bottom).

**Fix**: Check the name. Within one module a function may be defined after its caller; across modules, make sure the module providing the function comes first.

---

### 3.7 Wrong number of arguments

```xfawa
fn add(a, b) {
    return a + b
}
fn main() {
    print(add(1))
}
```

Diagnostic:

```
[error:syntax] Incorrect number of arguments passed to called function!
  %0 = call i64 @"demo:add"(i64 1)
```

**Cause**: The argument count does not match the parameter count, producing an invalid call that LLVM verification rejects.

**Fix**: `print(add(1, 2))`.

---

### 3.8 Missing `main`

```
[error:syntax] No entry point found. Define main().
```

**Cause**: Every program needs a `main` entry point.

**Fix**: Define `fn main() { ... }` in some code block.

---

### 3.9 Float array index (truncated)

```xfawa
int a = [10, 20, 30]
print(a[1.5])    // 20: index 1.5 truncates toward zero to 1
print(a[0.9])    // 10: index 0.9 truncates to 0
```

No error is reported, but it is easy to hit the wrong slot.

**Cause**: floating-point indexes are truncated toward zero before the array access.

**Fix**: always use integer variables or literals as indexes to keep the intent clear:

```xfawa
int i = 1
print(a[i])      // 20
```

---

## 4. Runtime Pitfalls

### 4.1 Integer division by zero

```xfawa
int z = 0
print(1 / z)
```

- With the default optimization (`-O2`), a constant divide-by-zero may be folded; measured output is `0` (undefined behavior).
- With `-O0`, or when the divisor is only known at run time, the process dies from a hardware exception with exit code `-1073741676` (hex `0xC0000094`, `STATUS_INTEGER_DIVIDE_BY_ZERO`).

**Fix**: Check the divisor first:

```xfawa
if z != 0 {
    print(1 / z)
} else {
    print("division by zero")
}
```

---

### 4.2 Array out of bounds

```xfawa
int a = [1...3]
print(a[10])
```

Compiles, prints `0` (reads memory outside the array; contents are undefined and may crash).

**Cause**: Array access has no bounds checking.

**Fix**: Use `for-in`, or maintain the index range yourself:

```xfawa
int a = [1...3]
for item in a {
    print(item)
}
```

---

### 4.3 `break` outside a loop

```xfawa
fn main() {
    break
}
```

Compiles and exits normally, doing nothing.

**Cause**: `break` outside a loop is not diagnosed; it is a no-op.

**Fix**: Make sure `break` is inside `while` / `for`; use `return` to exit a function early.

---

## 5. Quick Reference

| Symptom / Diagnostic | Likely cause | Fix |
|----------------------|--------------|-----|
| `Unexpected token: = =` | Assignment `=` used in a condition | Use `==` |
| `Integer arithmetic operators only work with integral types!` | Array/pointer in `- * / %`, wrong argument count/type | Check that operands are numeric scalars |
| `Expected '}' to close module` | Unbalanced braces | Check `fn` / `if` / `else` endings |
| `Expected expression, got: } }` | `return` without a value | Write `return 0` or remove it |
| `Expected output box identifier after ','` | Multiple values passed to `print` | Concatenate with `+` |
| `Undefined function: xxx` | Missing/misspelled function, or module order | Check definition and module order |
| `Incorrect number of arguments ...` | Argument count mismatch | Pass all parameters |
| `No entry point found` | No `main` | Define `fn main()` |
| `Undefined variable: xxx` | Variable not declared or misspelled | Declare it (`auto` / explicit type) before use |
| `Variable 'x' is used without a type declaration` | Declaration without a type (old implicit style) | Declare with `auto x = ...` or `int x = ...` |
| Decimals truncated to integers | Float assigned to `int` / `long` (truncates toward zero) | Use `float` / `double` when you need fractions |
| `double` comparison is slightly off | Literals parsed as `float`; floats must not be compared with `==` | See 2.1, compare with a tolerance |
| Integer division always yields integers | Both sides are `int` (e.g. `1 / 2`) | Make one side a float, see 3.2 |
| Exit code `0xC0000094` | Integer division by zero | Check the divisor |

---

## 6. Debugging Tips

1. **Fix the first error first**: A parse error produces a cascade of follow-up messages.
2. **Reproduce with `-O0`**: Optimization can fold undefined behavior (such as division by zero); disabling it exposes the problem.
3. **Inspect IR with `--emit-llvm`**: Type problems are obvious in the `.ll` file (for example, `mul ptr` means a pointer was multiplied).
4. **`[error:syntax]` is not only for grammar**: Codegen and LLVM verification errors use the same prefix; read the English message and the IR snippet that follows.
5. **`-k` keeps intermediate files** and `-d` enables debug output, which helps trace the compilation pipeline.

---

## Related Documents

- [Operators](./Operators.md)
- [Data Types](./DataTypes.md)
- [Control Flow](./ControlFlow.md)
- [Built-in Functions](./Builtins.md)
- [Basic Syntax](./BasicSyntax.md)
