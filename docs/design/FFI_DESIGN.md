# xfawa FFI 设计方案

## 现状

xfawa 编译器已经通过 LLVM IR `declare` 调用外部 C ABI 函数（`xr_*` 渲染 API 48 个、`xruntime` CRT 替代品若干）。但这硬编码在 codegen 里，用户无法声明**自己的**外部 C 函数。

FFI 让 xfawa 程序员直接调用系统 libc、Win32 API、SDL、自行编写的 C 库。

---

## 一、类型映射

### 现有类型的 C 对应

| xfawa 类型 | C 类型 | LLVM IR | 字节宽度 | 说明 |
|-----------|--------|---------|---------|------|
| `int` | `int32_t` | `i32` | 4 | 已有 |
| `long` | `int64_t` | `i64` | 8 | 已有 |
| `float` | `float` | `float` | 4 | 已有 |
| `double` | `double` | `double` | 8 | 已有 |
| `bool` | `_Bool` | `i1` | 1 | 已有（FFI 侧按 i32 传） |
| `string` | `const char*` | `ptr` | 8 | 已有（NUL 终止，只读） |
| `ptr` | `void*` | `ptr` | 8 | **新增**：不透明指针 |

### 新增类型：`ptr`

```
ptr — 不透明指针（void*）
```

- **不可解引用**（安全）：不能直接读写 ptr 指向的内存
- **可以判空**：`if p == null` / `if p != null`
- **可以传给 FFI 函数**：这是它的主要用途
- **可以转 int**：`int(p)`（截断为地址值，用于比较）
- **可以转 ptr**：`ptr(0)` = null
- **可以转 string**：`string(p)` — 不允许（太危险），如需读 C 字符串用 `cstr.string(p)` 内置

### 数组与指针

| xfawa | C 对应 | 说明 |
|-------|--------|------|
| `int[]` | `int32_t*` | FFI 调用时自动衰减为首元素指针 |
| `float[]` | `float*` | 同上 |
| `double[]` | `double*` | 同上 |
| `string` | `const char*` | 已有 |

数组传给 FFI 函数时**自动取首元素地址**，无需手动取地址。数组长度信息不传递（C 惯例），调用者自行管理。

### 不支持的类型（第一版）

- **struct** — C 结构体太复杂（对齐、位域、union），留给后续版本
- **union** — 同上
- **函数指针** — 第一版通过 `fnptr` 类型支持回调（见下文）
- **引用/出参** — 用 `ptr` + FFI 函数包装（后续可加 `ref` 类型）

---

## 二、语法设计

### 2.1 `#ffi` 块：声明外部 C 函数

```xfawa
#ffi libc {
    fn printf(fmt: string, ...) -> int
    fn fopen(path: string, mode: string) -> ptr
    fn fread(buf: ptr, size: int, count: int, file: ptr) -> int
    fn fclose(file: ptr) -> void
    fn sqrt(x: double) -> double
    fn getpid() -> int
}
```

- `#ffi 库名 { ... }` — 声明来自"库名"的 C 函数
- `fn` 与 xfawa 函数语法一致（参数标注类型，返回类型用 `->`）
- `...` 表示 C variadic（只有 C variadic，不是 xfawa 的）
- `-> void` 表示无返回值
- `#ffi` 块内**只有声明**，没有函数体

### 2.2 调用

FFI 函数与普通函数调用语法完全一致：

```xfawa
#hello {
    fn main() {
        printf("Hello from C!\n")
        ptr file = fopen("test.txt", "w")
        if file != null {
            fclose(file)
        }
        printf("sqrt(2) = %f\n", sqrt(2.0))
    }
}
```

### 2.3 函数指针（回调）

C 库经常接受函数指针（`qsort` 的比较器、`atexit`、信号处理器等）。

xfawa 用 `fnptr` 类型包装：

```xfawa
#ffi libc {
    fn qsort(base: ptr, nmemb: int, size: int, compare: fnptr) -> void
    fn atexit(func: fnptr) -> int
}

#app {
    fn compare(a: ptr, b: ptr) -> int {
        // C qsort 传的是 void*，xfawa 侧需要解引用
        // 第一版：通过 FFI 内置 cstr.string / int.load 等辅助函数
        ...
    }

    fn main() {
        int[] data = [5, 2, 8, 1, 9]
        qsort(data, 5, 4, fnptr(compare))
    }
}
```

- `fnptr(fn_name)` — 将 xfawa 函数转换为函数指针
- `fnptr` 类型可传给 FFI 函数
- **限制**：xfawa 函数必须与 C 签名完全匹配（参数类型、调用约定）
- **不安全**：参数不匹配 = 未定义行为（与 C 一致）

### 2.4 `--link` 编译器标志

```bash
xfawac app.xf -o app --link m --link pthread
```

- `--link <name>` — 链接系统库（等价于 `-l<name>`）
- 多次使用链接多个库
- 传递给最终 `cc` / `lld` 链接命令

---

## 三、内置 FFI 辅助函数

由于 xfawa 的 `ptr` 不可解引用（安全），提供一组内置辅助函数操作 C 内存：

```xfawa
#ffi builtins { ... }   // 这些由编译器内置，不需要 #ffi 声明

// 读写 C 内存（安全边界由调用者负责）
int.load(p: ptr, offset: int) -> int          // 读 *(int*)(p + offset)
long.load(p: ptr, offset: int) -> long
float.load(p: ptr, offset: int) -> float
double.load(p: ptr, offset: int) -> double

int.store(p: ptr, offset: int, value: int)    // 写 *(int*)(p + offset)
float.store(p: ptr, offset: int, value: float)

cstr.string(p: ptr) -> string                  // 读 C 字符串（NUL 终止）→ xfawa string
cstr.length(p: ptr) -> int                     // strlen

mem.alloc(size: int) -> ptr                    // malloc
mem.free(p: ptr)                               // free
mem.set(p: ptr, value: int, size: int)         // memset
mem.copy(dst: ptr, src: ptr, size: int)        // memcpy
```

这些函数由编译器直接生成 LLVM IR（调用 xruntime 提供的底层实现）。

---

## 四、编译器实现方案

### 4.1 解析

1. Parser 识别 `#ffi <name> { ... }` 块
2. 块内的 `fn` 声明 → `FFIDeclaration` AST 节点
3. 每个 FFIDeclaration 包含：函数名、参数类型列表、返回类型、是否 variadic

### 4.2 Codegen

1. 遍历所有 FFIDeclaration
2. 为每个生成 `llvm::Function::Create(ExternalLinkage, "c_<name>", module)`
3. 函数名加 `c_` 前缀避免与 xr_* 冲突（或者用原始名，因为 C 符号本来就是全局的）
4. 调用时直接 `CreateCall(ffiFunc, args)` — 与普通函数一致

### 4.3 类型映射（codegen 层）

```cpp
llvm::Type* ffiTypeToLLVM(VarType type) {
    switch (type) {
        case INT:    return builder.getInt32Ty();
        case LONG:   return builder.getInt64Ty();
        case FLOAT:  return builder.getFloatTy();
        case DOUBLE: return builder.getDoubleTy();
        case BOOL:   return builder.getInt32Ty();  // C _Bool 提升为 i32
        case STRING: return builder.getPtrTy();     // const char*
        case PTR:    return builder.getPtrTy();     // void*
        case FNPTR:  return builder.getPtrTy();     // function pointer
        default:     return builder.getPtrTy();
    }
}
```

### 4.4 数组传参

```xfawa
int[] arr = [1, 2, 3, 4, 5]
c_process_data(arr, 5)   // arr 自动取首元素地址 → ptr
```

Codegen：检测到 FFI 调用的参数是数组时，`CreateGEP` 取首元素地址（或 `CreateExtractValue`）。

### 4.5 链接

编译器在链接阶段把 `--link` 指定的库名追加到 `cc` 命令：

```bash
# 控制台
cc obj.o xruntime.a -lm -lpthread -o app

# 窗口
cc obj.o xruntime.a -lxgraphics -lm -o app
```

### 4.6 动态加载（未来）

```xfawa
#ffi-dynamic "libmylib.so" {
    fn my_function(x: int) -> int
}
```

Codegen 生成 `dlopen` + `dlsym` 调用序列（Windows 用 `LoadLibraryA` + `GetProcAddress`）。运行时找不到库则报错。第一版不做。

---

## 五、xfawa 代码示例

### 调用 libc 数学函数

```xfawa
#ffi libm {
    fn sin(x: double) -> double
    fn cos(x: double) -> double
    fn pow(x: double, y: double) -> double
}

#math_demo {
    fn main() {
        double angle = 0.5
        printf("sin(%.4f) = %.4f\n", angle, sin(angle))
        printf("cos(%.4f) = %.4f\n", angle, cos(angle))
        printf("2^10 = %.0f\n", pow(2.0, 10.0))
    }
}
```

### 读写文件

```xfawa
#ffi libc {
    fn fopen(path: string, mode: string) -> ptr
    fn fclose(file: ptr) -> int
    fn fprintf(file: ptr, fmt: string, ...) -> int
}

#file_demo {
    fn main() {
        ptr file = fopen("output.txt", "w")
        if file == null {
            print("Failed to open file!")
            return
        }
        fprintf(file, "Hello from xfawa FFI!\n")
        fprintf(file, "Answer: %d\n", 42)
        fclose(file)
        print("File written successfully")
    }
}
```

### 调用 Win32 API（Windows 专属）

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

编译：
```bash
xfawac win_demo.xf -o win_demo --link user32
```

### 回调

```xfawa
#ffi libc {
    fn qsort(base: ptr, nmemb: int, size: int, compare: fnptr) -> void
    fn malloc(size: int) -> ptr
    fn free(p: ptr) -> void
}

#sort_demo {
    fn compare_ints(a: ptr, b: ptr) -> int {
        int x = int.load(a, 0)
        int y = int.load(b, 0)
        if x < y { return -1 }
        if x > y { return 1 }
        return 0
    }

    fn main() {
        ptr data = malloc(5 * 4)   // 5 个 int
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

---

## 六、安全模型

| 操作 | 安全性 | 说明 |
|------|--------|------|
| 调用 FFI 函数 | ⚠️ 不安全 | 参数类型不匹配 = UB（与 C 一致） |
| 传 string 给 C | ✅ 安全 | xfawa string 是 NUL 终止的 |
| 传数组给 C | ⚠️ 不安全 | 长度不传递，C 侧越界 = UB |
| `ptr` 解引用 | ❌ 禁止 | 通过 `X.load` / `X.store` 受控访问 |
| `fnptr` 回调 | ⚠️ 不安全 | C 签名必须精确匹配 |
| `mem.alloc`/`mem.free` | ⚠️ 不安全 | 手动内存管理 |
| int ↔ ptr 转换 | ❌ 不安全 | 可绕过类型系统 |

FFI 本质上是 unsafe 的。设计选择是：**不隐藏不安全性，但让安全操作容易、不安全操作明确**。

---

## 七、实现优先级

### 第一版（MVP）

1. ✅ `#ffi` 块解析（`#ffi <name> { fn ... }`）
2. ✅ `ptr` 类型（LLVM `ptr`，判空，传参）
3. ✅ LLVM IR `declare` 生成
4. ✅ FFI 调用 codegen（直接 `CreateCall`）
5. ✅ `--link` 编译器标志
6. ✅ variadic `...` 支持

### 第二版

7. `fnptr` 回调
8. `X.load` / `X.store` 内存读写内置
9. `cstr.string` / `cstr.length`
10. `mem.alloc` / `mem.free` / `mem.set` / `mem.copy`

### 第三版（可选）

11. `#ffi-dynamic`（dlopen/LoadLibrary）
12. `ref` 出参类型
13. struct 映射（如果需要）
14. C 头文件自动解析（`xfawac --ffi-bindings header.h`）

---

## 八、与现有 xr_* ABI 的关系

`xr_*` 函数已经通过 `declareFunction` 硬编码在 codegen 里。FFI 做好之后，这些声明可以迁移到标准的 `#ffi xgraphics { ... }` 块中（作为编译器内置 FFI 声明），但这是纯重构，行为不变。

```
现在的架构：
  compiler → 硬编码 declareFunction("xr_...") → LLVM IR → link xraphics

FFI 之后的架构：
  compiler → 解析 #ffi xgraphics { ... } → LLVM IR → link xgraphics
  compiler → 解析用户 #ffi libc { ... } → LLVM IR → link libc

  两条路径统一，xr_* 变成"编译器自带的 #ffi 声明"。
```

---

## 九、类型安全增强（未来）

**方案 A：C 头文件解析器**

```bash
xfawac --ffi-bindings /usr/include/stdio.h > stdio.xffi
```

生成 `.xffi` 文件（xfawa FFI 绑定格式）：

```
#ffi libc {
    fn printf(fmt: string, ...) -> int
    fn fopen(path: string, mode: string) -> ptr
    ...
}
```

用户只需：

```xfawa
include "stdio.xffi"
```

**方案 B：类型安全包装器**

```xfawa
#ffi-safe libc {
    safe fn fopen(path: string, mode: string) -> ptr?   // 返回 nullable
    safe fn fclose(file: ptr) -> Result                 // 返回错误类型
}
```

`safe` 前缀生成包装代码：返回值检查、空指针检查、错误码转换。这些留给后续版本。

---

## 十、总结

| 维度 | 设计 |
|------|------|
| 声明语法 | `#ffi <lib> { fn name(params) -> ret }` |
| 指针类型 | `ptr`（不透明，不可解引用，可判空/传参） |
| 函数指针 | `fnptr`（`fnptr(fn_name)` 转换） |
| variadic | `...`（仅 FFI 声明侧） |
| 链接 | `--link <lib>` 编译器标志 |
| 内存访问 | `X.load(p, offset)` / `X.store(p, offset, v)` 内置 |
| C 字符串 | `cstr.string(p)` / `cstr.length(p)` |
| 安全模型 | 不隐藏不安全，但安全操作容易 |
| 与 xr_* 关系 | xr_* 未来迁移为编译器内置 `#ffi xgraphics` 声明 |

**核心设计原则：FFI 是 xfawa 的"逃生舱口"——当你需要系统级能力时可以到达，但日常代码不应该依赖它。**