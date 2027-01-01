# FFI（外部函数接口）

本文档介绍 xfawa 的 FFI 系统——让 xfawa 程序直接调用 C 语言函数。

---

## 什么是 FFI？

FFI（Foreign Function Interface，外部函数接口）让 xfawa 程序直接调用 C 语言函数。

**为什么需要 FFI？** xfawa 的内置功能有限（`print`、数学函数、窗口渲染）。有了 FFI，你可以调用：
- 系统 C 库（`printf`、`fopen`、`malloc`）
- 数学库（`sin`、`cos`、`pow`）
- Win32 API（Windows 专属功能）
- SDL、OpenGL 等第三方库
- 你自己写的 C 代码

---

## 快速开始

### 第一步：声明 C 函数

```xfawa
#ffi libc {
    fn printf(fmt: string, ...) -> int
    fn fopen(path: string, mode: string) -> ptr
    fn fclose(file: ptr) -> int
}
```

### 第二步：调用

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

### 第三步：编译

```bash
xfawac hello.xf -o hello --link m
```

`--link m` 表示链接数学库（如果你用了 `#ffi libm`）。如果只用 libc，不需要 `--link`。

---

## 声明语法

### `#ffi` 块

```xfawa
#ffi 库名 {
    fn 函数名(参数名: 类型, ...) -> 返回类型
}
```

**规则**：
- `#ffi` 块放在文件的**顶层**（和 `#hello`、`#app` 同级）
- 库名只是标注（告诉读者函数来自哪个库），**不会自动链接**
- 块内每个 `fn` 是一个**声明**（没有函数体）
- 参数必须标注类型
- 返回类型用 `->` 指定，省略时默认无返回值
- `...` 表示 C 可变参数（只有 FFI 声明中可用）

### 完整示例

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

### 多个同名库

同一个库可以有多个 `#ffi` 块（编译器会合并）：

```xfawa
#ffi libc {
    fn fopen(path: string, mode: string) -> ptr
}

#ffi libc {
    fn fclose(file: ptr) -> int
}
```

---

## `ptr` 类型（不透明指针）

`ptr` 是一个 64 位地址值。它**不能直接读/写**（不透明），但可以：

| 操作 | 语法 | 说明 |
|------|------|------|
| 判断是否为空 | `p == null` / `p != null` | 最常用操作 |
| 传给 C 函数 | `fclose(p)` | 主要用途 |
| 从 C 函数接收 | `ptr p = fopen(...)` | 主要用途 |
| 赋值/传递 | `ptr q = p` | 拷贝地址 |
| 转为 int（调试） | `int(p)` | 截断为地址值 |

**不能做的**：
- `p[0]` / `*p` — 不能解引用（用 `int.load` 代替）
- `p + 1` — 不能做指针算术
- `string(p)` — 不能直接转字符串（用 `cstr.string(p)` 代替）

### null

```xfawa
ptr p = fopen("test.txt", "r")
if p == null {
    print("文件打开失败")
}
```

`null` 等于 C 的 `NULL`（值为 0 的指针）。

---

## 内存读写内置函数

| 函数 | 作用 | 等价 C 代码 |
|------|------|-------------|
| `int.load(p, offset)` | 读一个 32 位整数 | `*(int*)(p + offset)` |
| `long.load(p, offset)` | 读一个 64 位整数 | `*(int64_t*)(p + offset)` |
| `float.load(p, offset)` | 读一个浮点数 | `*(float*)(p + offset)` |
| `double.load(p, offset)` | 读一个双精度数 | `*(double*)(p + offset)` |
| `int.store(p, offset, v)` | 写一个 32 位整数 | `*(int*)(p + offset) = v` |
| `long.store(p, offset, v)` | 写一个 64 位整数 | `*(int64_t*)(p + offset) = v` |
| `float.store(p, offset, v)` | 写一个浮点数 | `*(float*)(p + offset) = v` |
| `double.store(p, offset, v)` | 写一个双精度数 | `*(double*)(p + offset) = v` |
| `cstr.string(p)` | 读 NUL 终止字符串 | `char* s = (char*)p` |
| `cstr.length(p)` | 字符串长度 | `strlen(p)` |
| `mem.alloc(size)` | 分配内存 | `malloc(size)` |
| `mem.free(p)` | 释放内存 | `free(p)` |
| `mem.set(p, val, size)` | 填充内存 | `memset(p, val, size)` |
| `mem.copy(dst, src, n)` | 拷贝内存 | `memcpy(dst, src, n)` |

**这些函数由编译器直接生成 LLVM IR**，不需要 `#ffi` 声明。

### 使用示例

```xfawa
#ffi libc {
    fn malloc(size: int) -> ptr
    fn free(p: ptr) -> void
}

#memory_demo {
    fn main() {
        // 分配 4 字节（一个 int）
        ptr p = malloc(4)

        // 写入值
        int.store(p, 0, 42)

        // 读取值
        int x = int.load(p, 0)
        print("Loaded: " + string(x))   // 42

        // 释放
        free(p)
    }
}
```

---

## 数组与 FFI

### 数组传给 C 函数

```xfawa
#ffi libc {
    fn qsort(base: ptr, nmemb: int, size: int, compare: fnptr) -> void
}

#sort_demo {
    fn main() {
        int[] data = [5, 2, 8, 1, 9]
        qsort(data, 5, 4, fnptr(compare))   // data 自动取首元素地址
    }
}
```

**规则**：
- 数组传给 FFI 函数时**自动取首元素地址**（等价于 `&data[0]`）
- **不拷贝**——C 和 xfawa 共享同一块内存
- **不传递长度**——C 惯例，调用者自行管理
- C 侧修改数组内容对 xfawa 侧**可见**（同一块内存）

### 从 C 接收数组数据

```xfawa
#ffi libc {
    fn malloc(size: int) -> ptr
    fn free(p: ptr) -> void
}

#recv_demo {
    fn main() {
        ptr buf = malloc(10 * 4)   // 10 个 int 的空间
        // ... 传给某个 C 函数填充 ...
        
        for (int i = 0; i < 10; i++) {
            int val = int.load(buf, i * 4)   // 读取第 i 个 int
            print("data[" + string(i) + "] = " + string(val))
        }
        free(buf)
    }
}
```

---

## 函数指针（回调）

C 库经常接受函数指针作为参数（`qsort` 的比较器、`atexit`、信号处理器等）。

xfawa 用 `fnptr(fn_name)` 将自己的函数转为 C 函数指针：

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

**签名必须精确匹配** C 期望的回调签名。不匹配 = 未定义行为。

---

## `--link` 编译器标志

```bash
xfawac app.xf -o app --link m --link pthread
```

| 标志 | 说明 | 等价 |
|------|------|------|
| `--link m` | 链接数学库 | `-lm` |
| `--link pthread` | 链接线程库 | `-lpthread` |
| `--link user32` | 链接 Win32 user32 | `-luser32` |
| `--link mylib` | 链接自定义库 | `-lmylib` |

每个 `--link <name>` 生成 `-l<name>` 传给链接器。多次使用链接多个库。

---

## 类型映射表

| xfawa 类型 | C 类型 | LLVM IR | 字节 | FFI 可用 |
|-----------|--------|---------|------|---------|
| `int` | `int32_t` | `i32` | 4 | ✅ |
| `long` | `int64_t` | `i64` | 8 | ✅ |
| `float` | `float` | `float` | 4 | ✅ |
| `double` | `double` | `double` | 8 | ✅ |
| `bool` | `_Bool` | `i32`(FFI 侧) | 4 | ✅ |
| `string` | `const char*` | `ptr` | 8 | ✅ |
| `ptr` | `void*` | `ptr` | 8 | ✅ |
| `int[]` | `int32_t*` | `ptr` | 8 | ✅（自动衰减） |
| `float[]` | `float*` | `ptr` | 8 | ✅（自动衰减） |
| `fnptr` | 函数指针 | `ptr` | 8 | ✅ |

---

## 安全模型

FFI 是**不安全的**。编译器做类型检查（xfawa 侧类型正确性），但不做语义检查（C 侧是否正确使用指针）。

| 操作 | 安全级别 | 说明 |
|------|----------|------|
| `printf("hello")` | ✅ 安全 | 类型匹配，不会越界 |
| `fopen("a.txt", "r")` | ✅ 安全 | 返回 ptr 或 null |
| `fclose(p)` | ⚠️ 需检查 | p 可能是 null |
| `int.load(p, 999999)` | ❌ 不安全 | 可能越界读取 |
| `mem.free(p)` | ⚠️ 需检查 | double-free = UB |
| `qsort(data, 5, 4, fnptr(f))` | ⚠️ 需检查 | f 的签名必须匹配 |
| `mem.alloc(0)` | ⚠️ 需检查 | 实现定义 |

**原则：FFI 是"逃生舱口"——需要系统级能力时使用，日常代码不应该依赖它。**

---

## 完整示例：自定义 C 库

参见 `tests/ffi_demo/` 目录：

- `mylib.c` — 自定义 C 库（7 个函数）
- `ffi_demo.xf` — xfawa 程序（调用 C 库）
- `README.md` — 编译步骤

---

## 与 `xr_*` 渲染 API 的关系

`xr_*` 函数（窗口渲染 API）也使用 C ABI。FFI 实现后，你可以用 FFI 语法声明它们（虽然编译器已经内置了这些声明）：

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

但通常不需要手动声明——编译器已经内置了这些。

---

## 常见错误

| 错误 | 原因 | 解决 |
|------|------|------|
| `Unknown function 'fopen'` | 忘记 `#ffi` 声明 | 添加 `#ffi` 块 |
| `undefined reference to fopen` | 忘记 `--link` | 添加 `--link` |
| `type mismatch in FFI call` | 参数类型不匹配 | 检查类型映射表 |
| `Segmentation fault` | C 侧越界访问 | 用调试器定位 |
| `null pointer dereference` | 没检查 null | 添加 `if p != null` |

---

## 相关文档

- [FFI 设计文档](../design/FFI_DESIGN.md) — 设计原理
- [FFI 实现文档](../FFI_IMPLEMENTATION.md) — 编译器实现细节
- [FFI Demo](../../tests/ffi_demo/) — 完整示例
- [数据类型](DataTypes.md) — 基础类型参考

---

**版本**: 1.0  
**日期**: 2027-01-01  
**状态**: MVP 实现