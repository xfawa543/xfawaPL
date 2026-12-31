# xfawaPL Mods 系统功能文档

## 概述

Mods 系统是 xfawaPL 的模块化扩展机制，允许用户自定义语法、修改关键字以及导出可复用的函数。该系统通过 `.xfmod` 文件实现，由 mods 识别内核解析和执行。

## 版本信息

- **当前内核版本**: mods-a-1.0.3
- **版本号规则**: `<mods名称>-<版本标识>-<主版本号>.<次版本号>.<修订号>`
  - `mods`: 代表 mods 识别内核
  - `a`: alpha 版本标识（beta 为 `b`，正式版无标识）
  - `主版本号`: 不向下兼容的版本更新
  - `次版本号`: 向下兼容的功能性更新
  - `修订号`: 仅修复 bug 的小版本更新

## 核心功能

### 0. 元信息块 (#[meta])

元信息块用于存储 mod 文件的作者、版本等元数据信息。

#### 语法格式
```
#[meta] {
    author: <作者名称>
    version: <版本号>
    description: <描述信息>
    license: <许可证>
}
```

#### 支持的属性
| 属性 | 类型 | 说明 |
|------|------|------|
| `author` | 字符串 | mod 作者 |
| `version` | 字符串/数字 | mod 版本号 |
| `description` | 字符串 | mod 描述 |
| `license` | 字符串 | 许可证类型 |

#### 示例
```
#[meta] {
    author: xfawa
    version: 1.0.0
    description: "A custom probability syntax mod"
    license: MIT
}

#prob_syntax {
    @add {
        name: prob
        syntax: prob <min_value> <max_value> { <action> }
        logic: {
            int prob_p = rnd(<min_value>, <max_value>)
            int prob_r = rnd(1, 100)
            if prob_r <= prob_p {
                <action>
            }
        }
    }
}
```

#### 特性
- 元信息块是可选的，不包含 `#[meta]` 的 mod 文件仍可正常工作
- 每个 mod 文件建议只包含一个元信息块
- 元信息块可以出现在文件的任意位置
- 属性值可以是字符串（需要引号）或标识符/数字（不需要引号）

### 1. 语法修改功能

语法修改允许将 xfawaPL 的关键字替换为自定义名称。

#### 语法格式
```
"原关键字" => "新关键字"
```

#### 示例
```
#test {
    fn main() {
        "print" => "pr"
        "if" => "wiw"
        "else" => "bv"
    }
}
```

#### 实现原理
- 通过字符串替换实现
- 在编译预处理阶段应用修改
- 支持任意关键字的重命名

### 2. 语法添加功能 (@add 指令)

使用 `@add` 指令可以添加全新的语法结构，扩展语言功能。

#### 语法格式
```
@add {
    name: <语法名称>
    syntax: <语法模式>
    logic: <逻辑实现>
}
```

#### 参数占位符
- `<param_name>`: 普通参数
- `<action>`: 代码块参数

#### 示例 1: 概率执行语法
```
#prob_syntax {
    @add {
        name: prob
        syntax: prob <min_value> <max_value> { <action> }
        logic: {
            int prob_p = rnd(<min_value>, <max_value>)
            int prob_r = rnd(1, 100)
            if prob_r <= prob_p {
                <action>
            }
        }
    }
}
```

#### 示例 2: 随机选择语法
```
#random {
    @add {
        name: pick
        syntax: pick <array> { <var> }
        logic: {
            int <var> = rnd(<array>)
        }
    }
}
```

#### 示例 3: 几率触发语法
```
@add {
    name: chance
    syntax: chance <percent>% { <action> }
    logic: {
        int _chance_val = rnd(1, 100)
        if _chance_val <= <percent> {
            <action>
        }
    }
}
```

#### 限制
- 单个 mod 最多添加 256 个自定义语法
- 语法名称必须唯一

### 3. 公共函数导出

Mods 支持定义可被外部调用的公共函数。

#### 语法格式
```
fn <命名空间>:<函数名>() {
    <函数体>
}
```

#### 示例
```
#pub {
    fn main() {
        fn pub:test() {
            print("hi")
        }
    }
}
```

调用方式：`pub:test()`

### 4. 内部函数

不带命名空间的函数为内部函数，仅在 mod 内部可见。

#### 示例
```
#pub_with_internal {
    fn main() {
        fn pub:publicFunc() {
            print("public function")
        }
        
        fn helper() {
            print("internal helper")
        }
    }
}
```

- `pub:publicFunc()`: 公共函数，可被外部调用
- `helper()`: 内部函数，仅限内部使用

### 5. 命名空间策略

命名空间策略由 `xfawa_namespace_policy.h` 定义，用于管理和限制命名空间的使用。

命名空间系统已完全开放，用户可以自定义任意命名空间（除保留命名空间外）。

#### 保留命名空间

以下命名空间被系统保留，用户无法使用：

| 命名空间 | 用途 |
|----------|------|
| `core` | 核心功能 |
| `sys` | 系统功能 |
| `runtime` | 运行时功能 |
| `compiler` | 编译器功能 |
| `internal` | 内部功能 |
| `builtin` | 内置功能 |
| `std` | 标准库 |
| `ext` | 扩展功能 |
| `lib` | 库功能 |

#### 命名空间验证规则

```cpp
// 检查是否为保留命名空间
bool isReserved(const std::string& ns)

// 检查是否为有效的用户命名空间
bool isValidUserNamespace(const std::string& ns)
```

#### 命名空间限制

- 不能使用保留命名空间
- 不能使用多级命名空间（如 `pub:xxx:xxx`，即命名空间名称中不能包含冒号 `:`）

#### 错误信息

- 使用保留命名空间时：
  ```
  Namespace 'xxx' is reserved and cannot be used. 
  Reserved namespaces: core, sys, runtime, compiler, internal, builtin, std, ext, lib
  ```

- 使用多级命名空间时：
  ```
  Invalid namespace 'xxx:yyy'. Multi-level namespaces (containing ':') are not allowed.
  ```

#### 示例

```
#valid_example {
    fn main() {
        fn pub:myFunction() {
            print("valid public function")
        }
        
        fn mylib:helper() {
            print("valid custom namespace")
        }
        
        fn utils:process() {
            print("another valid namespace")
        }
    }
}

// 以下命名空间是非法的：
// fn core:test() {}       // 错误：core 是保留命名空间
// fn std:func() {}        // 错误：std 是保留命名空间
// fn pub:sub:func() {}    // 错误：多级命名空间不被允许
// fn mylib:sub:func() {}  // 错误：多级命名空间不被允许
```

## 文件结构

### Mod 文件结构
```
#<块名称> {
    fn main() {
        // 语法修改
        "old" => "new"
        
        // 公共函数定义
        fn ns:funcName() {
            // ...
        }
        
        // 内部函数定义
        fn internalFunc() {
            // ...
        }
    }
    
    // 语法添加
    @add {
        name: syntaxName
        syntax: ...
        logic: ...
    }
}
```

## 冲突处理

当多个 mod 尝试修改同一关键字时，会产生冲突。

### 冲突示例
```
// conflict_a.xfmod
#mod_conflict_a {
    fn mod() {
        "print" => "prA"
    }
}

// conflict_b.xfmod
#mod_conflict_b {
    fn mod() {
        "print" => "prB"
    }
}
```

### 冲突信息结构
```
ConflictInfo {
    type: 冲突类型
    name: 冲突的语法名称
    firstMod: 第一个 mod 名称
    firstLoadOrder: 加载顺序
    secondMod: 第二个 mod 名称
    secondLoadOrder: 加载顺序
    line: 行号
}
```

## 系统架构

### 核心组件

| 文件 | 功能 |
|------|------|
| `mods_system.cpp` | 主系统实现，词法分析器，语法分析器 |
| `mod_loader.cpp` | Mod 文件加载器 |
| `xfawa_mods_kernel.cpp` | Mods 内核实现 |
| `mods_parser.cpp` | 语法解析器 |
| `mods_lexer.cpp` | 词法分析器 |
| `xfawa_namespace_policy.h` | 命名空间策略定义 |

### 数据结构

#### ModToken
```
ModToken {
    type: ModTokenType    // Token 类型
    text: string          // Token 文本
    line: int             // 行号
    column: int           // 列号
}
```

#### AddedSyntax
```
AddedSyntax {
    name: string                    // 语法名称
    syntaxPattern: string           // 语法模式
    logicCode: string               // 逻辑代码
    parameters: vector<SyntaxParameter>  // 参数列表
    parameterOrder: vector<string>  // 参数顺序
    line: int                       // 定义行号
    maxSyntaxCount: int             // 最大语法数量
    modName: string                 // 所属 mod 名称
    loadOrder: int                  // 加载顺序
}
```

#### SyntaxModification
```
SyntaxModification {
    from: string         // 原语法
    to: string           // 新语法
    line: int            // 行号
    modName: string      // 所属 mod 名称
    loadOrder: int       // 加载顺序
}
```

## 支持的关键字

Mods 系统识别以下关键字：
- `fn` - 函数定义
- `if` - 条件判断
- `else` - 否则分支
- `while` - 循环
- `break` - 跳出循环
- `return` - 返回
- `true` - 布尔真
- `false` - 布尔假
- `print` - 打印输出
- `import` - 导入
- `name` - 语法名称
- `syntax` - 语法定义
- `logic` - 逻辑实现
- `action` - 动作

## 支持的运算符

| 运算符 | 说明 |
|--------|------|
| `+` `-` `*` `/` `%` | 算术运算 |
| `==` `!=` `<` `<=` `>` `>=` | 比较运算 |
| `&&` `\|\|` | 逻辑运算 |
| `=` | 赋值 |
| `=>` | 映射箭头 |
| `->` | 箭头 |
| `...` | 范围运算符 |

## 编译流程

1. **加载阶段**: 读取 `.xfmod` 文件内容
2. **词法分析**: 将源码转换为 Token 序列
3. **语法分析**: 解析块、函数、修改指令等
4. **冲突检测**: 检查语法修改冲突
5. **应用修改**: 将修改应用到目标源码
6. **编译执行**: 编译处理后的代码

## 注意事项

1. 如果编译的代码没有导入 mod，则跳过 mod 检查步骤直接编译
2. 一个代码块内不能定义两个函数（后续可能开放）
3. 如需定义多个函数，可在第一个函数内部定义嵌套函数
4. 语法修改在预处理阶段完成，不影响编译器核心逻辑
