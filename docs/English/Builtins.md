# Built-in Functions

This document introduces built-in functions in xfawaPL.

---

## Output Function

### print

Output content to console or specified target.

#### Syntax

```xfawa
print(value)              // Output to console
print(value, box_id)      // Output to window component
```

#### Parameters

| Parameter | Type | Description |
|------|------|------|
| `value` | any | Value to output |
| `box_id` | string | Window box component ID |

#### Example

```xfawa
#print_demo {
    fn main() {
        print("Hello, World!")
        print(42)
        print(3.14)
        print(true)
        
        int arr = [1, 2, 3]
        print(arr)
    }
}
```

#### Output to Window Component

```xfawa
#window_print {
    fn main() {
        window {
            width: 400
            height: 300
            title: "Print Demo"
            
            box {
                id: output
                x: 50
                y: 50
                width: 300
                height: 200
                text: "Output here"
            }
            
            button {
                x: 150
                y: 260
                width: 100
                height: 30
                text: "Print"
                
                print("Button clicked!", output)
            }
        }
    }
}
```

---

## Random Function

### rnd

Generate random numbers or randomly select elements from an array.

#### Syntax

```xfawa
rnd(array)           // Randomly select an element from array
rnd(min, max)        // Generate random integer between min and max
```

#### Parameters

| Parameter | Type | Description |
|------|------|------|
| `array` | array | Array |
| `min` | int | Minimum value |
| `max` | int | Maximum value |

#### Return Value

- From array: Returns random element from array
- Range random: Returns random integer between min and max

#### Example

```xfawa
#rnd_demo {
    fn main() {
        int arr = [1, 2, 3, 4, 5]
        
        print("Random from array:")
        print(rnd(arr))
        
        print("Random 1-10:")
        print(rnd(1, 10))
        
        print("Random 1-100:")
        print(rnd(1, 100))
    }
}
```

---

## Input System

### Console Input: input()

`input()` reads one line from the console (trailing newline stripped); the value type is decided by the declared type of the receiving variable. An optional prompt is printed before reading (like Python's `input("prompt")`):

```xfawa
string name = input("Enter your name: ")
int age = input("Age: ")
double x = input()        // parsed as double (e.g. "2.5" → 2.5)
float f = input()         // parsed as float
long l = input()          // parsed as integer (range ±2^63-1)
bool b = input()          // only accepts true / false / 1 / 0
auto s = input()          // auto infers string
auto c = string.input("City: ")   // X.input() supports prompts too
```

Parsing rules for numeric types:

- Leading and trailing blanks are allowed (`"  42  "` equals `"42"`)
- **Non-numeric input or trailing garbage (`"abc"`, `"12abc"`, an empty line) prints `[input error] ... is not a valid int` and exits**
- **Out-of-range values (e.g. `"2147483648"` for `int`) print `[input error] ... overflows int` and crash**
- The `int` boundary values `2147483647` / `-2147483648` are accepted and do not crash

The variable must be declared with a type (or `auto`) before receiving `input()`.

> For the full parsing rules, failure/overflow behaviour and common mistakes see [Input Function](./InputFunction.md).

### Conversion Functions and X.input()

Generic conversion functions (usable in any expression):

| Conversion | Behaviour |
|------------|-----------|
| `int(x)` ← float/double | Truncates toward zero (`int(3.9)` → `3`) |
| `int(x)` ← long | In-range values (±2147483647) convert; **out of range prints `[conversion error] ... overflows int` and crashes** |
| `long(x)` ← int | Direct, lossless promotion |
| `int`/`long`/`float`/`double`/`bool`(x) ← string | Parsed as the target type with the same rules as `input()` (failure exits, overflow crashes) |
| `string(x)` ← any | Converted to text (`string(1.5)` → `"1.500000"`, `string(true)` → `"true"`) |
| `bool(x)` ← number | Non-zero is `true` |

`X.input()` is shorthand for "read a line as this type", exactly equivalent to the string conversion:

```xfawa
auto n = int.input()      // same as auto n = int(input())
auto d = double.input()   // same as auto d = double(input())
auto s = string.input()   // same as auto s = string(input())
```

When declaring a variable, the conversion type must match the declared type (`int n = int(...)` is valid; `long n = int(...)` is a compile error); `auto` simply takes the conversion type.

### Mouse and Keyboard Input

xfawaPL provides built-in mouse and keyboard input variables, readable inside `loop {}` blocks or button events.

### Mouse Input

| Variable | Type | Description |
|----------|------|-------------|
| `mouse.x` | int | Current mouse X coordinate |
| `mouse.y` | int | Current mouse Y coordinate |
| `mouse.dx` | int | Horizontal mouse movement for current frame |
| `mouse.dy` | int | Vertical mouse movement for current frame |
| `mouse.left` | bool | Whether left button is pressed |
| `mouse.right` | bool | Whether right button is pressed |
| `mouse.middle` | bool | Whether middle button is pressed |
| `mouse.wheel` | int | Wheel scroll value |

```xfawa
loop {
    if mouse.left {
        print("Left button pressed")
    }
    camera.look(yaw=mouse.dx, pitch=mouse.dy)
}
```

### Keyboard Input

All keys return boolean values (`true` = pressed, `false` = released).

| Variable | Description |
|----------|-------------|
| `keyboard.w` | W key (forward) |
| `keyboard.a` | A key (left) |
| `keyboard.s` | S key (backward) |
| `keyboard.d` | D key (right) |
| `keyboard.space` | Space key (jump/up) |
| `keyboard.shift` | Shift key (run/sprint) |
| `keyboard.ctrl` | Ctrl key (crouch/lower) |

```xfawa
loop {
    if keyboard.w {
        camera.move.forward(0.1)
    }
    if keyboard.shift {
        camera.move.forward(0.2)
    }
}
```

---

## Related Documents

- [Built-in Functions Advanced Usage](./advanced/BuiltinsAdvanced.md)
- [Control Flow](./ControlFlow.md)
- [Window System](./WindowSystem.md)
