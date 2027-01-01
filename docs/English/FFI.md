# FFI (Foreign Function Interface)

This document describes xfawa's FFI system — calling C functions directly from xfawa programs.

---

## What is FFI?

FFI (Foreign Function Interface) lets xfawa programs call C functions directly.

**Why FFI?** xfawa's built-in features are limited (`print`, math, window rendering). With FFI, you can call:
- System C libraries (`printf`, `fopen`, `malloc`)
- Math libraries (`sin`, `cos`, `pow`)
- Win32 API (Windows-specific features)
- Third-party libraries (SDL, OpenGL, etc.)
- Your own C code

---

## Quick Start

### Step 1: Declare C functions

```xfawa
#ffi libc {
    fn printf(fmt: string, ...) -> int
    fn fopen(path: string, mode: string) -> ptr
    fn fclose(file: ptr) -> int
}
```

### Step 2: Call them

```xfawa
#hello {
    fn main() {
        printf("Hello from xfawa FFI!\n")
        ptr f = fopen("test.txt", "w")
        if f != null {
            fclose(f)
        }
    }
}
```

### Step 3: Compile

```bash
xfawac hello.xf -o hello --link m
```

`--link m` links the math library (if you use `#ffi libm`). If you only use libc, no `--link` is needed.

---

## Declaration Syntax

### `#ffi` Block

```xfawa
#ffi library_name {
    fn function_name(param_name: type, ...) -> return_type
}
```

**Rules**:
- `#ffi` blocks go at the **top level** of the file (same level as `#hello`, `#app`)
- The library name is documentation (tells the reader which library these functions come from) — it does **NOT** automatically link
- Each `fn` inside is a **declaration** (no function body)
- Parameters must have type annotations
- Return type uses `->`; omitting it means no return value
- `...` means C variadic (only available in FFI declarations)

### Complete Example

```xfawa
#ffi libc {
    fn fopen(path: string, mode: string) -> ptr
    fn fclose(file: ptr) -> int
    fn fprintf(file: ptr, fmt: string, ...) -> int
    fn puts(s: string) -> int
    fn malloc(size: int) -> ptr
    fn free(p: ptr) -> void
    fn exit(code: int) -> void
}

#ffi libm {
    fn sqrt(x: double) -> double
    fn sin(x: double) -> double
    fn cos(x: double) -> double
    fn pow(base: double, exp: double) -> double
}
```

### Multiple blocks for the same library

You can have multiple `#ffi` blocks for the same library (the compiler merges them):

```xfawa
#ffi libc {
    fn fopen(path: string, mode: string) -> ptr
}

#ffi libc {
    fn fclose(file: ptr) -> int
}
```

---

## `ptr` Type (Opaque Pointer)

`ptr` is a 64-bit address value. You **cannot directly read/write** the memory it points to (opaque), but you can:

| Operation | Syntax | Description |
|-----------|--------|-------------|
| Check for null | `p == null` / `p != null` | Most common operation |
| Pass to C function | `fclose(p)` | Primary use case |
| Receive from C | `ptr p = fopen(...)` | Primary use case |
| Assign/pass | `ptr q = p` | Copies the address |
| Cast to int (debug) | `int(p)` | Truncates to address value |

**What you CANNOT do**:
- `p[0]` / `*p` — no dereferencing (use `int.load` instead)
- `p + 1` — no pointer arithmetic
- `string(p)` — cannot cast to string (use `cstr.string(p)` instead)

### null

```xfawa
ptr p = fopen("test.txt", "r")
if p == null {
    print("Failed to open file")
}
```

`null` is equivalent to C's `NULL` (a pointer with value 0).

---

## Memory Access Builtins

| Function | Purpose | Equivalent C |
|----------|---------|--------------|
| `int.load(p, offset)` | Read a 32-bit integer | `*(int*)(p + offset)` |
| `long.load(p, offset)` | Read a 64-bit integer | `*(int64_t*)(p + offset)` |
| `float.load(p, offset)` | Read a float | `*(float*)(p + offset)` |
| `double.load(p, offset)` | Read a double | `*(double*)(p + offset)` |
| `int.store(p, offset, v)` | Write a 32-bit integer | `*(int*)(p + offset) = v` |
| `long.store(p, offset, v)` | Write a 64-bit integer | `*(int64_t*)(p + offset) = v` |
| `float.store(p, offset, v)` | Write a float | `*(float*)(p + offset) = v` |
| `double.store(p, offset, v)` | Write a double | `*(double*)(p + offset) = v` |
| `cstr.string(p)` | Read NUL-terminated string | `char* s = (char*)p` |
| `cstr.length(p)` | String length | `strlen(p)` |
| `mem.alloc(size)` | Allocate memory | `malloc(size)` |
| `mem.free(p)` | Free memory | `free(p)` |
| `mem.set(p, val, size)` | Fill memory | `memset(p, val, size)` |
| `mem.copy(dst, src, n)` | Copy memory | `memcpy(dst, src, n)` |

**These functions are built into the compiler** — no `#ffi` declaration needed.

### Example

```xfawa
#ffi libc {
    fn malloc(size: int) -> ptr
    fn free(p: ptr) -> void
}

#memory_demo {
    fn main() {
        ptr p = malloc(4)      // Allocate 4 bytes (one int)
        int.store(p, 0, 42)    // Write 42
        int x = int.load(p, 0) // Read back
        print("Loaded: " + string(x))   // 42
        free(p)
    }
}
```

---

## Arrays and FFI

### Passing arrays to C functions

```xfawa
#ffi libc {
    fn qsort(base: ptr, nmemb: int, size: int, compare: fnptr) -> void
}

#sort_demo {
    fn main() {
        int[] data = [5, 2, 8, 1, 9]
        qsort(data, 5, 4, fnptr(compare))   // data auto-decays to &data[0]
    }
}
```

**Rules**:
- Arrays passed to FFI functions **automatically decay to a pointer** to their first element (equivalent to `&data[0]`)
- **No copy** — C and xfawa share the same memory
- **No length passed** — C convention, caller manages it
- C-side modifications to the array are **visible** to xfawa (same memory)

### Receiving array data from C

```xfawa
#ffi libc {
    fn malloc(size: int) -> ptr
    fn free(p: ptr) -> void
}

#recv_demo {
    fn main() {
        ptr buf = malloc(10 * 4)   // space for 10 ints
        // ... pass to a C function to fill ...
        
        for (int i = 0; i < 10; i++) {
            int val = int.load(buf, i * 4)
            print("data[" + string(i) + "] = " + string(val))
        }
        free(buf)
    }
}
```

---

## Function Pointers (Callbacks)

C libraries often accept function pointers as arguments (qsort's comparator, atexit, signal handlers, etc.).

xfawa uses `fnptr(fn_name)` to convert its functions to C function pointers:

```xfawa
#ffi libc {
    fn qsort(base: ptr, nmemb: int, size: int, compare: fnptr) -> void
}

#callback_demo {
    fn compare_ints(a: ptr, b: ptr) -> int {
        int x = int.load(a, 0)
        int y = int.load(b, 0)
        if x < y { return -1 }
        if x > y { return 1 }
        return 0
    }

    fn main() {
        ptr data = malloc(5 * 4)
        int.store(data, 0, 5)
        int.store(data, 4, 2)
        int.store(data, 8, 8)
        int.store(data, 12, 1)
        int.store(data, 16, 9)

        qsort(data, 5, 4, fnptr(compare_ints))

        for (int i = 0; i < 5; i++) {
            print(string(int.load(data, i * 4)))
        }
        free(data)
    }
}
```

**The signature must exactly match** what C expects. Mismatch = undefined behavior.

---

## `--link` Compiler Flag

```bash
xfawac app.xf -o app --link m --link pthread
```

| Flag | Description | Equivalent |
|------|-------------|------------|
| `--link m` | Link math library | `-lm` |
| `--link pthread` | Link thread library | `-lpthread` |
| `--link user32` | Link Win32 user32 | `-luser32` |
| `--link mylib` | Link custom library | `-lmylib` |

Each `--link <name>` generates `-l<name>` passed to the linker. Use multiple times to link multiple libraries.

---

## Type Mapping Table

| xfawa Type | C Type | LLVM IR | Bytes | FFI Usable |
|-----------|--------|---------|------|-----------|
| `int` | `int32_t` | `i32` | 4 | ✅ |
| `long` | `int64_t` | `i64` | 8 | ✅ |
| `float` | `float` | `float` | 4 | ✅ |
| `double` | `double` | `double` | 8 | ✅ |
| `bool` | `_Bool` | `i32`(FFI side) | 4 | ✅ |
| `string` | `const char*` | `ptr` | 8 | ✅ |
| `ptr` | `void*` | `ptr` | 8 | ✅ |
| `int[]` | `int32_t*` | `ptr` | 8 | ✅ (auto-decay) |
| `float[]` | `float*` | `ptr` | 8 | ✅ (auto-decay) |
| `fnptr` | function pointer | `ptr` | 8 | ✅ |

---

## Safety Model

FFI is **unsafe**. The compiler does type checking (xfawa-side type correctness), but does NOT do semantic checking (whether C uses pointers correctly).

| Operation | Safety Level | Description |
|-----------|-------------|-------------|
| `printf("hello")` | ✅ Safe | Types match, no overflow |
| `fopen("a.txt", "r")` | ✅ Safe | Returns ptr or null |
| `fclose(p)` | ⚠️ Check needed | p might be null |
| `int.load(p, 999999)` | ❌ Unsafe | Out-of-bounds read |
| `mem.free(p)` | ⚠️ Check needed | double-free = UB |
| `qsort(data, 5, 4, fnptr(f))` | ⚠️ Check needed | f's signature must match |
| `mem.alloc(0)` | ⚠️ Check needed | Implementation-defined |

**Principle: FFI is an "escape hatch" — use it when you need system-level capabilities, but don't depend on it for everyday code.**

---

## Complete Example: Custom C Library

See the `tests/ffi_demo/` directory:

- `mylib.c` — custom C library (7 functions)
- `ffi_demo.xf` — xfawa program (calls the C library)
- `README.md` — build steps

---

## Relationship with `xr_*` Rendering API

The `xr_*` functions (window rendering API) also use the C ABI. After FFI, you can declare them with FFI syntax (though the compiler already has them built-in):

```xfawa
#ffi xgraphics {
    fn xr_create_window(width: int, height: int, title: string) -> int
    fn xr_show_window() -> int
    fn xr_poll_events() -> int
    fn xr_should_close() -> int
    fn xr_begin_frame() -> int
    fn xr_end_frame() -> int
    fn xr_draw_rect(x: int, y: int, w: int, h: int, color: int) -> int
}
```

But usually you don't need to declare them manually — the compiler has them built-in.

---

## Common Errors

| Error | Cause | Solution |
|-------|-------|----------|
| `Unknown function 'fopen'` | Missing `#ffi` declaration | Add `#ffi` block |
| `undefined reference to fopen` | Missing `--link` | Add `--link` |
| `type mismatch in FFI call` | Parameter type mismatch | Check type mapping table |
| `Segmentation fault` | C-side out-of-bounds access | Use a debugger |
| `null pointer dereference` | Didn't check for null | Add `if p != null` |

---

## Related Documents

- [FFI Design Document](../design/FFI_DESIGN.md) — Design rationale
- [FFI Implementation Document](../FFI_IMPLEMENTATION.md) — Compiler implementation details
- [FFI Demo](../../tests/ffi_demo/) — Complete example
- [Data Types](DataTypes.md) — Basic type reference

---

**Version**: 1.0  
**Date**: 2027-01-01  
**Status**: MVP implementation