# xfawa FFI 实现文档

## 什么是 FFI？

FFI（Foreign Function Interface，外部函数接口）让 xfawa 程序直接调用 C 语言函数。

**为什么需要 FFI？** xfawa 的内置功能有限（print、math、窗口渲染）。有了 FFI，你可以调用：
- 系统 C 库（`printf`、`fopen`、`malloc`）
- 数学库（`sin`、`cos`、`pow`）
- Win32 API（Windows 专属功能）
- SDL、OpenGL 等第三方库
- 你自己写的 C 代码

---

## 语法完整参考

### 1. 声明 C 函数

```xfawa
#ffi 库名 {
    fn 函数名(参数名: 类型, ...) -> 返回类型
}
```

**规则**：
- `#ffi` 块放在文件的**顶层**（和 `#hello`、`#app` 同级）
- 库名只是标注（告诉读者这些函数来自哪个库），**不会自动链接**
- 块内每个 `fn` 是一个**声明**（没有函数体）
- 参数必须标注类型
- 返回类型用 `->` 指定，省略时默认无返回值

**示例**：
```xfawa
#ffi libc {
    fn fopen(path: string, mode: string) -> ptr    // 返回指针
    fn fclose(file: ptr) -> int                     // 返回 int
    fn printf(fmt: string, ...) -> int              // 可变参数
    fn free(p: ptr)                                 // 无返回值
}
```

### 2. 调用 C 函数

FFI 函数和普通函数的调用方式完全一样：

```xfawa
#app {
    fn main() {
        printf("Hello!\n")           // 直接调用
        double s = sqrt(2.0)         // 接收返回值
        ptr f = fopen("a.txt", "r")  // 接收指针
    }
}
```

### 3. `ptr` 类型（不透明指针）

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
- `string(p)` — 不能直接转字符串

### 4. `null` 关键字

```xfawa
ptr p = fopen("test.txt", "r")
if p == null {
    print("文件打开失败")
} else {
    print("文件已打开")
    fclose(p)
}
```

`null` 等于 C 的 `NULL`（值为 0 的指针）。

### 5. 内存读写内置函数

| 函数 | 作用 | 等价 C 代码 |
|------|------|-------------|
| `int.load(p, offset)` | 读一个 32 位整数 | `*(int*)(p + offset)` |
| `long.load(p, offset)` | 读一个 64 位整数 | `*(long*)(p + offset)` |
| `float.load(p, offset)` | 读一个浮点数 | `*(float*)(p + offset)` |
| `double.load(p, offset)` | 读一个双精度数 | `*(double*)(p + offset)` |
| `int.store(p, offset, v)` | 写一个 32 位整数 | `*(int*)(p + offset) = v` |
| `float.store(p, offset, v)` | 写一个浮点数 | `*(float*)(p + offset) = v` |
| `cstr.string(p)` | 读 NUL 终止字符串 | `char* s = (char*)p` |
| `cstr.length(p)` | 字符串长度 | `strlen(p)` |
| `mem.alloc(size)` | 分配内存 | `malloc(size)` |
| `mem.free(p)` | 释放内存 | `free(p)` |
| `mem.set(p, val, size)` | 填充内存 | `memset(p, val, size)` |
| `mem.copy(dst, src, n)` | 拷贝内存 | `memcpy(dst, src, n)` |

**这些函数由编译器直接生成 LLVM IR**，不需要 `#ffi` 声明。

### 6. 数组传给 C 函数

```xfawa
#ffi libc {
    fn qsort(base: ptr, nmemb: int, size: int, compare: fnptr) -> void
}

#sort_demo {
    fn main() {
        int[] data = [5, 2, 8, 1, 9]
        // 数组自动衰减为首元素地址（&data[0]）
        // 不传递长度信息 — C 惯例
        qsort(data, 5, 4, fnptr(compare))
        // C 侧修改 data 对 xfawa 侧可见（同一块内存）
    }
}
```

### 7. 函数指针（回调）

```xfawa
fn my_compare(a: ptr, b: ptr) -> int {
    int x = int.load(a, 0)
    int y = int.load(b, 0)
    if x < y { return -1 }
    if x > y { return 1 }
    return 0
}

// 使用 fnptr(fn_name) 将 xfawa 函数转为 C 函数指针
qsort(data, 5, 4, fnptr(my_compare))
```

**签名必须精确匹配** C 期望的回调签名。不匹配 = 未定义行为。

---

## 编译命令

```bash
# 基本编译（不需要额外库）
xfawac app.xf -o app

# 链接系统库
xfawac app.xf -o app --link m --link pthread

# Windows：链接 user32（Win32 API）
xfawac app.xf -o app --link user32 --link gdi32
```

`--link <name>` 生成 `-l<name>` 传给链接器。多次使用可链接多个库。

---

## 完整示例：读写文件

```xfawa
#ffi libc {
    fn fopen(path: string, mode: string) -> ptr
    fn fclose(file: ptr) -> int
    fn fprintf(file: ptr, fmt: string, ...) -> int
}

#file_demo {
    fn main() {
        // 打开文件
        ptr f = fopen("output.txt", "w")
        
        // 检查是否成功（null = 失败）
        if f == null {
            print("无法打开文件！")
            return
        }
        
        // 写入内容
        fprintf(f, "Hello from xfawa!\n")
        fprintf(f, "Number: %d\n", 42)
        fprintf(f, "Float: %f\n", 3.14)
        
        // 关闭文件
        fclose(f)
        print("文件已写入")
    }
}
```

---

## 完整示例：调用 Win32 API

```xfawa
#ffi user32 {
    fn MessageBoxA(hwnd: ptr, text: string, caption: string, type: int) -> int
}

#win_demo {
    fn main() {
        MessageBoxA(null, "Hello from xfawa!", "xfawa FFI", 0)
    }
}
```

编译：`xfawac win_demo.xf -o win_demo --link user32`

---

## 类型映射表

| xfawa | C | LLVM IR | 字节 |
|-------|---|---------|------|
| `int` | `int32_t` | `i32` | 4 |
| `long` | `int64_t` | `i64` | 8 |
| `float` | `float` | `float` | 4 |
| `double` | `double` | `double` | 8 |
| `bool` | `_Bool` | `i32`(FFI 侧) | 4 |
| `string` | `const char*` | `ptr` | 8 |
| `ptr` | `void*` | `ptr` | 8 |
| `int[]` | `int32_t*` | `ptr` | 8 |
| `float[]` | `float*` | `ptr` | 8 |
| `fnptr` | 函数指针 | `ptr` | 8 |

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

## 实现细节（编译器内部）

### FFI 声明 → LLVM IR

```
xfawa 源码:
    #ffi libc { fn fopen(path: string, mode: string) -> ptr }

编译器生成 LLVM IR:
    declare ptr @fopen(ptr, ptr)

链接器在 libc 中找到 fopen 符号并解析。
```

### FFI 调用 → LLVM IR

```
xfawa 源码:
    ptr f = fopen("a.txt", "r")

编译器生成 LLVM IR:
    %1 = call ptr @fopen(ptr @".str.1", ptr @".str.2")
    store ptr %1, ptr %f
```

### --link → 链接命令

```
编译命令: xfawac app.xf -o app --link m

链接命令: cc app.o xruntime.a -lm -o app
                                    ^^^^ --link m 生成
```

### `null` 的 LLVM IR

```
xfawa 源码:
    if p == null { ... }

编译器生成 LLVM IR:
    %1 = icmp eq ptr %p, null
    br i1 %1, label %then, label %else
```

### ptr → bool（条件判断）

```
xfawa 源码:
    if p { ... }   // p != null 的简写

编译器生成 LLVM IR:
    %1 = icmp ne ptr %p, null
    br i1 %1, label %then, label %else
```

---

## 与 xr_* ABI 的关系

`xr_*` 函数已经硬编码在 codegen 的 `declareFunction()` 中。FFI 实现后，这些声明统一到同一条 codegen 路径。

```
现在:  compiler → 硬编码 declareFunction("xr_...") → LLVM IR → link xraphics
FFI后: compiler → 解析 #ffi xgraphics {...} → LLVM IR → link xgraphics
                    解析用户 #ffi libc {...}   → LLVM IR → link libc
```

---

## 第一版不做的事

| 功能 | 原因 | 未来计划 |
|------|------|----------|
| struct 映射 | C 结构体对齐/位域太复杂 | 第三版 |
| `#ffi-dynamic` (dlopen) | 增加复杂度 | 第三版 |
| C 头文件自动解析 | 需要 C parser | 第三版 |
| `ref` 出参类型 | 需要类型系统改动 | 第三版 |
| union | 太危险 | 不做 |

---

## 文件位置

- 设计文档: `docs/design/FFI_DESIGN.md`
- 本文档: `docs/FFI_IMPLEMENTATION.md`
- 测试文件: `tests/ffi_test.xf`
- 修改的编译器文件:
  - `src/include/xfawa_types.h` — PTR/FNPTR 类型 + FFI AST 节点
  - `src/include/xfawa_ast.h` — Program.ffiBlocks
  - `src/include/xfawa_lexer.h` — 无改动（keywords 在 lexer.cpp）
  - `src/lexer/lexer.cpp` — 新关键字
  - `src/include/xfawa_parser.h` — parseFFIBlock 声明
  - `src/parser/parser.cpp` — parseFFIBlock 实现 + null + ptr 变量
  - `src/include/xfawa_llvm_codegen.h` — setLinkLibraries + linkLibraries
  - `src/llvm/xfawa_llvm_codegen.cpp` — FFI declare + link libraries
  - `src/llvm/xfawa_codegen_types.cpp` — PTR/FNPTR in getLLVMType
  - `src/llvm/xfawa_codegen_expr.cpp` — ptr 比较 (p == null)
  - `src/main.cpp` — --link 标志

---

**版本**: 1.0  
**日期**: 2027-01-01  
**状态**: MVP 实现完成