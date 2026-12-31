# Quick Reference

The whole common syntax of xfawaPL on one page. Every snippet runs as-is.

> Language authors keep this page open every day while writing programs — C programmers keep ASCII tables on their desks.

---

## 0. Program Skeleton

```xfawa
#my_app {
    fn main() {
        print("Hello!")
    }
}
```

- `#name { ... }` is a module; `fn main()` is the entry point and is required.
- No semicolons — one statement per line.
- `//` line comments, `/* ... */` block comments.

---

## 1. Variables: a Type Is Required

```xfawa
int a = 1
long b = 3000000000
float c = 3.14
double d = 3.1415926535
bool e = true
string s = "hello"

auto x = 1          // auto infers: int / long / float / double / bool / string
auto y = 2.5 * f    // follows the expression → double

x = 2               // declared variables reassign directly
```

> ⚠️ `x = 1` (no type) is a **syntax error**. Declare with a type or `auto`.

---

## 2. Input

```xfawa
string name = input("Name: ")   // with a prompt (like Python)
int n = int(input("Number: "))  // parsed as integer
int m = int.input("ID: ")       // same as int(input("ID: "))
auto raw = input()              // auto infers string
double h = double.input("Height: ")
bool ok = bool.input("Yes? (true): ")   // only true/false/1/0
```

Numeric parsing: surrounding blanks are ignored; non-numeric input (`abc`, `12abc`, empty line) prints `[input error]` and **exits**; out of range (`2147483648` into `int`) **crashes**; the `int` boundaries `2147483647` / `-2147483648` are safe.

---

## 3. Output

```xfawa
print("text")
print(42)                     // integer
print(3.14)                   // float, prints 3.140000
print(true)                   // prints 1
print("a=" + 1)               // concatenation, numbers auto-convert → a=1
print("v=" + string(2.5))     // explicit conversion → v=2.500000
```

---

## 4. Operators

| Category | Operators | Notes |
|----------|-----------|-------|
| Arithmetic | `+ - * / %` | `7/2=3` (integer division), `7/2.0=3.5` |
| Comparison | `== != < <= > >=` | string `==` / `!=` compare contents (strcmp) |
| Logical | `&& \|\| !` | short-circuit |
| Negation | `-x` | works on floats and ints |

```xfawa
double sq = 1.5 * 1.5
int odd = 7 % 2          // 1
double mod = 7.5 % 2.0   // 1.5 (float modulo)
```

---

## 5. Type Conversion

```xfawa
int a = int(3.9)          // 3 (truncates toward zero)
long b = long(7)
double d = double("2.5")  // string parsed as the target type
string s = string(42)     // "42"
string t = string(true)   // "true"
bool c = bool(5)          // true (non-zero)
```

> In a declaration the conversion type must match the declared type: `int n = int(input())` ✓, `long n = int(input())` ✗. `auto` takes the conversion type.

---

## 6. Arrays

```xfawa
int arr = [1, 2, 3]           // element list
double ds = [1.5, 2.5]        // double array
int rng = [1...100]           // range form (int/long/float/double/bool)
print(arr[0])                 // 1
print(arr[-1])                // 3 (negative index counts from the end)
int sub = arr[0...2]          // slice

arr[0] = 99                   // element assignment ✓ (negative indices wrap)
arr[-1] = 7                   // same as arr[2] = 7
ds[1] = 9.75                  // types auto-convert (int→double etc.)

for v in arr {                // iteration
    print(v)
}
```

> Arrays as function arguments: `fn f(int[] arr)` / `fn f(int[3] arr)` (see section 7).

---

## 7. Functions

```xfawa
#my_app {
    fn add(int a, int b) -> int {    // parameter types are mandatory; return type uses ->
        return a + b
    }

    fn half(double x) -> double {    // arguments coerce to the signature: half(3) → 1.5
        return x / 2
    }

    fn fact(int n) -> int {          // recursion ✓
        int r = 1
        if (n > 1) { r = n * fact(n - 1) }
        return r
    }

    fn show(auto x) -> string {      // auto: type inferred from the call site (one instance per combination)
        return "值=" + string(x)
    }

    fn twice(auto x) -> auto {       // return type follows the arguments too
        return x + x
    }

    fn sum(int[] arr) -> int {       // array parameter (by reference, length carried)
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

> ⚠️ The old form `fn add(a, b)` (untyped parameters) was removed and is a syntax error. The return type `-> T` is optional (omitted = inferred from `return`); `-> auto` follows the arguments. Array parameter `int[3] arr` may carry a fixed length: only the first 3 elements are used.

---

## 8. Control Flow

```xfawa
if x > 0 { print("+") }
if (x > 0) { print("+") } else { print("-") }
if (x > 0) { ... } else if (x == 0) { ... } else { ... }

int i = 0
while (i < 10) {          // ⚠️ while requires parentheses
    i = i + 1
    if (i == 5) { break }     // break: leave the loop
    if (i % 2 == 1) { continue }  // continue: skip this round (for-in / for / loop too)
}

for (int i = 0; i < 10; i++) {   // C-style for (all three sections optional: for (;;) {})
    total += i                    // continue jumps to step; break exits
}

x++              // increment (statement or expression; x-- too)
++x              // prefix form: value is the new one; x++ yields the old value
x += 5           // compound assignment: x = x + 5 (also -= *= /=)
x *= 2
arr[i]++         // array elements support ++ and compound assignment

print(sqrt(16.0))        // 4 (math: sqrt pow abs floor ceil round sin cos tan min max PI)
print(1.5e10)            // scientific notation ✓

for item in arr { ... }   // for-in over an array
for v in [1...10] { ... } // over a range array

loop {                    // game loop (inside window blocks, runs per frame)
    ...
}
```

Numbers work directly as conditions: `0` / `0.0` is false, anything else is true.

---

## 9. Built-in Functions

```xfawa
rnd(1, 6)        // random integer
rnd(arr)         // random element from an array
len(s)           // string length (bytes)
len(arr)         // array element count

// Math package (arguments promote to double; abs on ints returns an int)
sqrt(x)   pow(b, e)   abs(x)   floor(x)   ceil(x)   round(x)
sin(x)    cos(x)      tan(x)
min(a, b) max(a, b)   PI
```

---

## 10. Pitfall Cheat Sheet

| Pitfall | Symptom | Correct way |
|---------|---------|-------------|
| No type on declaration | Syntax error | `auto x = ...` or `int x = ...` |
| `while cond {` | Syntax error | `while (cond) {` |
| `fn add(a, b)` without parameter types | syntax error (removed) | `fn add(int a, int b)` or `fn add(auto a, auto b)` |
| `int` receiving `2147483648` | overflow crash | use `long` |
| `print(a, b)` | second argument is a window output-box ID | concatenate: `print(a + b)` |
| `double d = 0.1` then `d*10 == 1.0` | `0` (literals are single precision) | compare with a tolerance |
| Division by zero | crash / prints 0 | check `!= 0` first |

> ⚠️ Inside array parameters `for-in` / `len(arr)` work; passing an array to an **untyped `auto` parameter** leaves the length unknown — annotate with `int[]`.

---

## 11. A Complete Mini Example

```xfawa
#guess {
    fn main() {
        int target = rnd(1, 100)
        int guess = 0
        int tries = 0
        while (guess != target) {
            guess = int(input("Guess 1-100: "))
            tries = tries + 1
            if (guess < target) {
                print("higher")
            } else if (guess > target) {
                print("lower")
            }
        }
        print("Got it! " + string(tries) + " tries")
    }
}
```

---

## Related Documents

- [Input Function](./InputFunction.md) — full input rules
- [Data Types](./DataTypes.md) — ranges and conversions
- [Control Flow](./ControlFlow.md) — if / while / for-in details
- [Common Errors](./CommonErrors.md) — diagnostic reference
