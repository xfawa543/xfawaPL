# xfawaPL 命令示例 / xfawaPL Command Examples

## 基本编译 / Basic Compilation

```bash
# 编译文件，输出到 bin/ 目录
# Compile file, output to bin/ directory
xfawac.exe hello.xf
```

## 指定输出 / Specify Output

```bash
# 指定输出文件名
# Specify output file name
xfawac.exe hello.xf -o myapp.exe
```

## 优化等级 / Optimization Level

```bash
# O0 - 关闭优化，用于调试
# O0 - Disable optimization, for debugging
xfawac.exe hello.xf -O0

# O1 - 基础优化
# O1 - Basic optimization
xfawac.exe hello.xf -O1

# O2 - 标准优化（默认，推荐）
# O2 - Standard optimization (default, recommended)
xfawac.exe hello.xf -O2

# O3 - 激进优化
# O3 - Aggressive optimization
xfawac.exe hello.xf -O3
```

## 生成中间文件 / Generate Intermediate Files

```bash
# 生成 LLVM IR 文件 (.ll)
# Generate LLVM IR file (.ll)
xfawac.exe hello.xf --emit-llvm

# 生成汇编文件 (.asm)
# Generate assembly file (.asm)
xfawac.exe hello.xf --emit-asm

# 同时生成 .ll 和 .asm 文件
# Generate both .ll and .asm files
xfawac.exe hello.xf --emit-llvm --emit-asm
```

## 保留中间文件 / Keep Intermediate Files

```bash
# 使用 -k 参数保留 .o 文件
# Use -k to keep .o files
xfawac.exe hello.xf -k
```

## 配置文件 / Configuration File

```ini
# xfawac.xfconf

# 调试信息 / Debug info
debug_info=false

# 警告信息 / Warnings
warnings=true

# 显示警告类型 / Show warning types
show_warning_types=true

# 保留.ll文件 / Preserve .ll file
emit_ll=false

# 保留.asm文件 / Preserve .asm file
emit_asm=false

# 优化等级 / Optimization level (O0, O1, O2, O3)
# O0 - 关闭优化，用于调试 / Disable optimization, for debugging
# O1 - 基础优化 / Basic optimization
# O2 - 标准优化（推荐）/ Standard optimization (recommended)
# O3 - 激进优化 / Aggressive optimization
optimization_level=O2

# 输出目录 / Output directory
output_dir=bin

# 中间文件目录 / Intermediate directory
intermediate_dir=build
```

## 输出目录说明 / Output Directory Description

| 文件类型 / File Type | 输出位置 / Location | 说明 / Description |
|---|---|---|---|
| `.exe` | `bin/` | 可执行文件 / Executable file |
| `.o` | `build/` | 中间文件（使用 -k 保留）/ Intermediate file (use -k to keep) |
| `.ll` | 当前目录 / Current directory | LLVM IR（使用 --emit-llvm）/ LLVM IR (use --emit-llvm) |
| `.asm` | 当前目录 / Current directory | 汇编文件（使用 --emit-asm）/ Assembly file (use --emit-asm) |

## 完整示例 / Complete Examples

```bash
# 编译并生成所有输出文件
# Compile and generate all output files
xfawac.exe hello.xf --emit-llvm --emit-asm -k

# 调试模式编译（无优化，生成 IR）
# Debug mode compilation (no optimization, generate IR)
xfawac.exe hello.xf -O0 --emit-llvm -d

# 发布模式编译（激进优化）
# Release mode compilation (aggressive optimization)
xfawac.exe hello.xf -O3
```

## 命令行参数汇总 / Command Line Arguments Summary

| 参数 / Argument | 说明 / Description |
|---|---|
| `-o, --output <file>` | 指定输出文件名 / Specify output file name |
| `-d, --debug` | 启用调试输出 / Enable debug output |
| `-k, --keep` | 保留临时文件 / Keep temporary files |
| `--emit-llvm` | 生成 LLVM IR 文件 / Generate LLVM IR file |
| `--emit-asm` | 生成汇编文件 / Generate assembly file |
| `-O0` | 关闭优化 / Disable optimization |
| `-O1` | 基础优化 / Basic optimization |
| `-O2` | 标准优化 / Standard optimization |
| `-O3` | 激进优化 / Aggressive optimization |
| `-c, --config <file>` | 指定配置文件 / Specify config file |
| `-n, --no-config` | 不使用配置文件 / Don't use config file |
| `-v, --version` | 显示版本信息 / Show version |
| `-h, --help` | 显示帮助信息 / Show help |
