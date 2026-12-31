# Data Types

This document introduces the data types supported by xfawaPL.

---

## Basic Types

| Type | Keyword | Description | Example |
|------|---------|-------------|---------|
| Integer | `int` | 32-bit signed integer | `int a = 42` |
| Long Integer | `long` | 64-bit signed integer | `long b = 3000000000` |
| Float | `float` | Single-precision floating point (32-bit) | `float c = 3.14` |
| Double | `double` | Double-precision floating point (64-bit) | `double e = 3.1415926535` |
| Boolean | `bool` | Boolean type | `bool d = true` |
| String | `string` | String type | `string s = "Hello"` |

---

## Variable Declaration

### Explicit Type Declaration (Recommended)

```xfawa
int a = 1
long b = 3000000000
float c = 3.14
double e = 3.1415926535
bool d = true
string s = "Hello, xfawaPL!"
```

### Automatic Type Inference (auto)

```xfawa
auto a = 1          // inferred as int
auto big = 3000000000   // inferred as long
auto f = 1.5        // inferred as float
auto d = 2.5 * f    // inferred as double
auto t = true       // inferred as bool
auto s = "hello"    // inferred as string
auto arr = [1.5, 2.5]   // inferred as a float array
auto rng = [1...5]      // inferred as an int array
auto name = input()     // inferred as string
```

> Note: **assigning without a type (such as `x = 1`) is now a syntax error**. Declare every variable with an explicit type (`int x = 1`) or with `auto` (`auto x = 1`). Already-declared variables can be reassigned directly (`x = 2`).

---

## Literals

### Number Literals

```xfawa
int num = 42
int max = 2147483647        // Maximum integer value
long bigNum = 3000000000    // Integer exceeding 32-bit uses long
long maxLong = 9223372036854775807  // Maximum long value
float pi = 3.14159
double precise = 3.1415926535
double scientific = 1.5e10  // scientific notation (e/E with optional sign)
double tiny = 2.5e-3
```

### Integer Range

- Integer (int) literal valid range: `-2147483648` to `2147483647`
- Long integer (long) literal valid range: `-9223372036854775808` to `9223372036854775807`
- Negative numbers are achieved through unary minus: `int neg = -42`

### Floating-Point Range

- `float`: roughly `±3.4e38`, about 7 significant decimal digits
- `double`: roughly `±1.8e308`, about 15 significant decimal digits
- Floating-point literals default to `float`; whenever a `double` variable or expression participates, the result is promoted to `double`
- Both `float` and `double` can be used directly as `if` / `while` conditions: `0.0` is false, any non-zero value is true

### Boolean Literals

```xfawa
bool yes = true
bool no = false
```

### String Literals

```xfawa
string text = "Hello, xfawaPL!"
string empty = ""
string multiline = "Line1\nLine2"    // Supports escape characters
```

#### Escape Characters

| Escape Sequence | Description |
|-----------------|-------------|
| `\n` | Newline |
| `\t` | Tab |
| `\r` | Carriage return |
| `\\` | Backslash |
| `\"` | Double quote |
| `\0` | Null character |

---

## Arrays

### Array Definition

#### Explicit Element List

```xfawa
int arr1 = [1, 2, 3, 4, 5]
int arr2 = [10, 20, 30]
float arr3 = [1.5, 2.25, 3.75]
double arr4 = [1.5, 2.25, 3.125]
```

The array element type follows the declaration on the left. For example, `double arr4 = [1.5, 2.25]` allocates 8-byte double elements; when the type is omitted, arrays containing decimals default to `float`.

#### Range Syntax

The range form `[a...b]` supports all numeric and boolean types; elements are generated in the declared type:

```xfawa
int arr1 = [1...10]      // Array from 1 to 10
int arr2 = [0...100]     // Array from 0 to 100
long arr3 = [1...100]    // long elements
float arr4 = [1...10]    // 1.0 to 10.0
double arr5 = [1...100]  // 1.0 to 100.0
bool arr6 = [0...1]      // false, true
```

`string` does not support the range form (string elements cannot be generated from an integer range).

### Array Indexing

```xfawa
int arr = [1, 2, 3, 4, 5]

print(arr[0])      // Access first element, output: 1
print(arr[2])      // Access third element, output: 3
print(arr[-1])     // Access last element, output: 5
print(arr[-2])     // Access second-to-last element, output: 4
```

### Array Range

```xfawa
int arr = [1...10]
int sub = arr[2...5]    // Get subarray from index 2 to 5
```

### Array Traversal

```xfawa
int arr = [1, 2, 3, 4, 5]

for item in arr {
    print(item)
}
```

---

## Type Conversion

xfawaPL is statically typed; types are determined at compile time. On assignment, function arguments and return values, the compiler automatically inserts the numeric conversions required by the target type.

### Numeric Type Promotion

- `int` → `long` / `float` / `double`
- `long` → `float` / `double` (large values may lose low bits)
- `float` → `double`
- `double` → `float` (may lose precision)

```xfawa
int a = 10
double b = a        // 10.0
float c = 3.5
double d = c        // 3.5
long e = 3
double f = e        // 3.0
```

### Floating Point to Integer

Conversions from floating point to integer truncate toward zero, they do not round:

```xfawa
int a = 1.9     // 1
int b = -1.9    // -1
long c = 2.75   // 2
```

### Integer vs Floating-Point Division

```xfawa
print(7 / 2)       // 3
print(7 / 2.0)     // 3.500000
double x = 7
print(x / 2)       // 3.500000
double y = 1 / 2   // 0.0: integer division happens first, then the result becomes double
```

### Booleans and Numbers

- `bool` participates in numeric arithmetic as 0 / 1 (`true + true` yields 2)
- Numbers can be used directly as conditions: `0` / `0.0` is false, everything else is true
- Conditions may also use `&&`, `||`, `!`

### Double-Precision Arithmetic

As soon as one side of an expression is a `double`, the whole expression is computed in double precision:

```xfawa
double x = 1.5
print(x + 1)        // 2.500000
print(x * 2)        // 3.000000
print(-x)           // -1.500000
print(x > 1.0)      // 1
```

### Explicit Conversion Functions

`int(x)` / `long(x)` / `float(x)` / `double(x)` / `bool(x)` / `string(x)` work in any expression:

```xfawa
int a = int(3.9)        // 3 (truncated toward zero)
long b = long(7)        // 7
string s = string(42)   // "42"
auto n = int("99")      // 99 (strings parse as the target type; failure exits)
```

`long` to `int` beyond the 32-bit range crashes; string-to-number follows the same rules as `input()`. The conversion type must match the declared type (`auto` takes the conversion type). See [Built-in Functions](./Builtins.md).

---

## Complete Example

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

## Related Documents

- [Data Types Advanced](./advanced/DataTypesAdvanced.md)
- [Basic Syntax](./BasicSyntax.md)
- [Operators](./Operators.md)
- [Built-in Functions](./Builtins.md)
- [Input Function](./InputFunction.md)
- [Common Errors](./CommonErrors.md)
