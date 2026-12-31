# Input Function (input)

This document covers the console input function `input()` in full: reading input, prompt text, type-based parsing, and the behaviour on failure and overflow.

---

## Overview

`input()` reads **one line** from the console (the trailing newline and carriage return are stripped). What it reads is inherently text; **the type is decided by the declaration of the receiving variable**:

- No conversion (`string` / `auto` receiver) → the raw text
- A numeric receiver (`int` / `long` / `float` / `double`) → parsed as that type
- Parse failure exits, range overflow crashes (see [Parsing Rules](#parsing-rules-numeric-types))

---

## Basic Usage

### Without a Prompt

```xfawa
#demo {
    fn main() {
        string name = input()
        print("Hello, " + name)
    }
}
```

Run-time behaviour (`>` marks user input):

```
> Tom
Hello, Tom
```

### With a Prompt

`input("prompt")` prints the prompt before reading (like Python's `input("prompt")`); the prompt must be a string expression:

```xfawa
#demo {
    fn main() {
        string name = input("Enter your name: ")
        int age = input("Age: ")
        print("Hello, " + name)
        print(age)
    }
}
```

Run-time behaviour:

```
Enter your name: > Tom
Age: > 12
Hello, Tom
12
```

---

## The Type Comes From the Declaration

The same input `42` yields different results depending on the declaration:

| Declaration | Code | Result of input `42` | Notes |
|-------------|------|----------------------|-------|
| `string` | `string s = input()` | `"42"` (text) | Raw text; any input is valid |
| `int` | `int n = input()` | `42` | Parsed as integer, range ±2147483647 |
| `long` | `long l = input()` | `42` | Parsed as integer, range ±2^63-1 |
| `float` | `float f = input()` | `42.000000` | Parsed as single-precision float |
| `double` | `double d = input()` | `42.000000` | Parsed as double-precision float |
| `bool` | `bool b = input()` | only `true` / `false` / `1` / `0` | Anything else errors out |
| `auto` | `auto s = input()` | `"42"` (text) | auto infers `string` |

> Note: declare the variable with a type (or `auto`) before receiving `input()`. Writing `x = input()` directly is a syntax error (see [Common Mistakes](#common-mistakes)).

---

## X.input() — Typed Reads

`X.input()` is shorthand for "read one line as this type" and is exactly equivalent to `X(input())`; prompts work here too:

```xfawa
auto n = int.input("ID: ")        // same as auto n = int(input("ID: "))
auto d = double.input()           // same as auto d = double(input())
auto s = string.input("City: ")   // same as auto s = string(input("City: "))
```

`auto` takes the type of `X.input()`: in `auto n = int.input()`, `n` is an `int`.

---

## Parsing Rules (Numeric Types)

When `int` / `long` / `float` / `double` receive input, the following rules apply:

### Accepted Formats

- Leading and trailing blanks are ignored: `"  42  "` equals `"42"`
- `int` / `long` accept signs: `-7`, `+7`
- `float` / `double` accept decimals and signs: `2.5`, `-1.25`

### Failure: Non-Numeric → Error and Exit

If the input is not a valid number, has trailing garbage, or is an empty line, `[input error]` is printed and the program **exits** (exit code 1):

```xfawa
int n = input()
print(n)
```

```
> abc
[input error] 'abc' is not a valid int
(program exits, exit code = 1)
```

```
> 12abc
[input error] '12abc' is not a valid int
(no prefix truncation; the whole line is invalid)
```

### Overflow: Out of Range → Crash

Values beyond the target range print `[input error]` and then **crash** (abort, same tier as divide-by-zero):

```
> 2147483648
[input error] '2147483648' overflows int
```

### Boundary Values

The `int` boundaries `2147483647` and `-2147483648` are valid inputs and **do not crash**:

| Input | Target | Result |
|-------|--------|--------|
| `2147483647` | `int` | `2147483647` ✓ |
| `-2147483648` | `int` | `-2147483648` ✓ |
| `2147483648` | `int` | overflow crash |
| `-2147483649` | `int` | overflow crash |
| `99999999999999999999` | `long` | overflow crash |

### Valid bool Inputs

`bool b = input()` accepts exactly these four (blanks around them are ignored):

- `true` → `1`
- `false` → `0`
- `1` → `1`
- `0` → `0`

Anything else (including `TRUE`, `yes`, `01`) errors out.

---

## Relation to Type Conversions

`input()` reads text; numeric types are *parsed* from it. The two steps can be written apart:

```xfawa
auto s = input()          // s is a string
int n = int(s)            // parse the text with a conversion function
```

Combining them as `X(input())` in a declaration is valid, but **the conversion type must match the declared type**:

```xfawa
int n = int(input())      // ✓ valid
long n = int(input())     // ✗ compile error: conversion type 'int' must match declared type 'long'
auto n = int(input())     // ✓ auto takes the conversion type
```

Full conversion rules: see [Built-in Functions](./Builtins.md).

---

## Common Mistakes

| Code | Result | Fix |
|------|--------|-----|
| `x = input()` (no type) | Syntax error: variables must declare a type | `auto x = input()` or `string x = input()` |
| `input(42)` (prompt not a string) | Compile error: prompt must be a string | `input("42")` or `input(string(42))` |
| `input("a", "b")` (multiple arguments) | Compile error: at most one argument | Keep a single prompt |
| `abc` into an `int` | Runtime exit: `[input error] ... is not a valid int` | Enter a valid integer, or receive as `string` |
| `2147483648` into an `int` | Crash: `[input error] ... overflows int` | Receive as `long` |

---

## Related Documents

- [Built-in Functions](./Builtins.md) — conversion functions and X.input()
- [Data Types](./DataTypes.md) — ranges and conversion rules per type
- [Common Errors](./CommonErrors.md) — frequent compile/runtime errors
