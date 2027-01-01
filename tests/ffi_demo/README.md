# xfawa FFI Demo

演示 xfawa 如何通过 FFI 调用自定义 C 库。

## 文件

| 文件 | 说明 |
|------|------|
| `mylib.c` | 一个简单的 C 库：加法、缩放、问候、斐波那契、数组求和、divmod |
| `ffi_demo.xf` | xfawa 程序：声明 `#ffi`、调用 C 函数、演示 `ptr` 和 `null` |

## C 函数清单

| C 函数 | xfawa 声明 | 演示内容 |
|--------|-----------|---------|
| `my_add(a, b)` | `fn my_add(a: int, b: int) -> int` | 最简单的 int 调用 |
| `my_scale(v, f)` | `fn my_scale(value: double, factor: double) -> double` | double 参数 |
| `my_greet(name)` | `fn my_greet(name: string) -> string` | string 参数 + string 返回 |
| `my_fibonacci(out, count)` | `fn my_fibonacci(out: ptr, count: int) -> void` | xfawa 数组 → C 指针，C 填充 |
| `my_array_sum(data, count)` | `fn my_array_sum(data: ptr, count: int) -> int` | C 读 xfawa 数组 |
| `my_divmod(a, b, q, r)` | `fn my_divmod(a: int, b: int, q: ptr, r: ptr) -> void` | 出参（ptr 写入） |
| `mylib_version()` | `fn mylib_version() -> int` | 无参数调用 |

## 编译步骤

### Linux

```bash
# 1. 编译 C 库
gcc -shared -fPIC -o libmylib.so mylib.c

# 2. 编译 xfawa 程序（--link mylib 让链接器找到 libmylib.so）
xfawac ffi_demo.xf -o ffi_demo --link mylib

# 3. 运行
LD_LIBRARY_PATH=. ./ffi_demo
```

### Windows

```bash
# 1. 编译 C 库
cl /LD mylib.c /Fe:mylib.dll

# 2. 编译 xfawa 程序
xfawac ffi_demo.xf -o ffi_demo.exe --link mylib

# 3. 运行（mylib.dll 需要在同目录）
.\ffi_demo.exe
```

## 语法要点

### 1. `#ffi` 声明

```xfawa
#ffi mylib {
    fn my_add(a: int, b: int) -> int
}
```

- `#ffi` 后面跟库名（`mylib`），这个名称告诉读者函数来自哪个库
- 库名**不会自动链接**，需要 `--link mylib` 编译器标志
- 块内每个 `fn` 是一个 C 函数声明（无函数体）

### 2. `ptr` 类型

```xfawa
ptr file = malloc(4)       // 从 C 获取指针
int x = int.load(file, 0)  // 通过内置函数读内存
free(file)                  // 通过 FFI 释放
```

- `ptr` 不能解引用（`p[0]` 不行）
- 用 `int.load(p, offset)` 读内存
- 用 `int.store(p, offset, v)` 写内存
- 用 `p == null` / `p != null` 判空

### 3. 数组传递

```xfawa
int[] fib = [0, 0, 0, 0, 0, 0, 0, 0, 0, 0]
my_fibonacci(fib, 10)  // fib 自动取首元素地址
// C 侧填充后，xfawa 侧可以读取
```

- 数组传给 FFI 函数时自动取首元素地址
- **不拷贝**——C 和 xfawa 共享同一块内存
- 不传递长度——调用者自行管理

### 4. `--link` 标志

```bash
xfawac ffi_demo.xf -o ffi_demo --link mylib
```

- `--link mylib` 生成 `-lmylib` 传给链接器
- 链接器在系统路径和当前目录搜索 `libmylib.so` / `mylib.dll`
- 多个库用多个 `--link`

## 预期输出

```
=== xfawa FFI Demo ===

Library version: 1
my_add(3, 7) = 10
my_scale(3.14, 2.0) = 6.28
Hello, xfawa! Welcome to xfawa FFI.
Fibonacci: 
  fib[0] = 0
  fib[1] = 1
  fib[2] = 1
  fib[3] = 2
  fib[4] = 3
  fib[5] = 5
  fib[6] = 8
  fib[7] = 13
  fib[8] = 21
  fib[9] = 34
Array sum: 15
17 divmod 5: quotient=3 remainder=2
Greeting: Hello, reverse me! Welcome to xfawa FFI.

=== FFI Demo Complete ===
```

## 注意事项

1. **C 签名必须精确匹配** — `fn my_add(a: int, b: int)` 对应 C 的 `int my_add(int a, int b)`
2. **数组不传递长度** — 如果 C 函数需要长度，作为单独参数传（如 `my_fibonacci(out, 10)`）
3. **字符串是只读的** — xfawa `string` 对应 C 的 `const char*`，C 侧不应该修改
4. **`ptr` 不可解引用** — 必须通过 `X.load` / `X.store` 内置函数访问内存
5. **手动内存管理** — `mem.alloc` / `free` 的职责在调用者