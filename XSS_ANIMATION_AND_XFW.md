# XSS动画参数和xfw库文件说明

## 版本信息

- **编译器版本**: 1.0.0-a.17
- **新增功能**: XSS动画参数、xfw库文件系统
- **更新日期**: 2026-06-08

---

## 一、XSS动画参数

### 1.1 概述

XSS动画参数允许在样式文件中定义组件的动画效果，动画会从上往下依次执行，直到没有animation参数为止。

### 1.2 语法格式

```xss
animation(初始值, 目标值)
```

- **初始值**: 动画的起始位置/尺寸（像素）
- **目标值**: 动画的结束位置/尺寸（像素）
- **单位**: 像素（px）

### 1.3 支持的动画属性

| 属性 | 说明 | 示例 |
|------|------|------|
| `x-animation` | X轴位置动画 | `x-animation: animation(10, 200)` |
| `y-animation` | Y轴位置动画 | `y-animation: animation(50, 150)` |
| `width-animation` | 宽度动画 | `width-animation: animation(100, 300)` |
| `height-animation` | 高度动画 | `height-animation: animation(40, 80)` |

### 1.4 完整示例

```xss
button {
    background-color: #2d7ff9
    text-color: white
    border-radius: 8
    border-width: 1
    border-color: #1d4fa0
    
    // X轴动画：从位置10移动到位置200
    x-animation: animation(10, 200)
    
    // Y轴动画：从位置50移动到位置150
    y-animation: animation(50, 150)
    
    // 宽度动画：从宽度100扩展到宽度300
    width-animation: animation(100, 300)
    
    // 高度动画：从高度40扩展到高度80
    height-animation: animation(40, 80)
}
```

### 1.5 动画执行机制

- **执行顺序**: 从上往下依次执行
- **动画时长**: 默认1000毫秒（1秒）
- **插值方式**: 线性插值
- **自动激活**: 动画在组件创建时自动开始

### 1.6 技术实现

动画系统包含以下核心组件：

1. **XRAnimation结构体**: 存储动画状态
   - `initialValue`: 初始值
   - `targetValue`: 目标值
   - `currentValue`: 当前值
   - `progress`: 动画进度（0.0-1.0）
   - `active`: 是否激活

2. **动画更新引擎**: 每帧更新动画状态
   - 计算经过时间
   - 更新进度值
   - 线性插值计算当前值

3. **动画应用**: 在绘制前应用动画值到组件

---

## 二、xfw库文件系统

### 2.1 概述

xfw库文件是xfawaPL的头文件系统，用于代码复用和函数声明。它继承了xfmod的开放函数机制，但专注于函数导出而非语法扩展。

### 2.2 与xfmod的区别

| 特性 | xfw | xfmod |
|------|-----|-------|
| **用途** | 头文件，代码复用 | 语法扩展，功能修改 |
| **文件扩展名** | `.xfw` | `.xfmod` |
| **主要功能** | 导出函数 | 修改语法、添加语法 |
| **命名空间** | 支持 | 支持 |
| **元信息** | 支持 | 支持 |

### 2.3 文件结构

```xfw
#[meta] {
    author: 作者名称
    version: 版本号
    description: "描述信息"
    license: 许可证
    library: 库名称
}

#library_name {
    fn main() {
        // 导出函数（带命名空间）
        fn namespace:functionName(params) {
            // 函数体
        }
        
        // 内部函数（无命名空间）
        fn internalFunction() {
            // 函数体
        }
    }
}
```

### 2.4 元信息属性

| 属性 | 类型 | 说明 |
|------|------|------|
| `author` | 字符串 | 库作者 |
| `version` | 字符串/数字 | 库版本号 |
| `description` | 字符串 | 库描述 |
| `license` | 字符串 | 许可证类型 |
| `library` | 字符串 | 库名称 |

### 2.5 导出函数规则

#### 命名空间规则

- **导出函数**: 必须包含命名空间（`ns:name`格式）
- **内部函数**: 不包含命名空间，仅在库内部可见
- **保留命名空间**: 不能使用（core, sys, runtime, compiler, internal, builtin, std, ext, lib）
- **多级命名空间**: 不允许（如 `ns:sub:name`）

#### 示例

```xfw
#math_utils {
    fn main() {
        // 导出函数 - 可被外部调用
        fn math:square(x) {
            return x * x
        }
        
        // 内部函数 - 仅库内部使用
        fn helper() {
            print("Internal helper")
        }
    }
}
```

### 2.6 使用xfw库

#### 导入库

```xf
%import "math_utils.xfw"
```

#### 调用导出函数

```xf
int result = math:square(5)
print(result)  // 输出: 25
```

### 2.7 完整示例

#### 创建xfw库（math_utils.xfw）

```xfw
#[meta] {
    author: xfawa
    version: 1.0.0
    description: "Math utility library"
    license: MIT
    library: math_utils
}

#math_utils {
    fn main() {
        fn math:square(x) {
            return x * x
        }
        
        fn math:cube(x) {
            return x * x * x
        }
        
        fn math:abs(x) {
            if x < 0 {
                return 0 - x
            }
            return x
        }
    }
}
```

#### 使用xfw库

```xf
#app {
    %import "math_utils.xfw"
    
    fn main() {
        int num = 5
        
        int squared = math:square(num)
        print(squared)  // 25
        
        int cubed = math:cube(num)
        print(cubed)    // 125
        
        int absolute = math:abs(-10)
        print(absolute) // 10
    }
}
```

### 2.8 技术实现

xfw系统包含以下核心组件：

1. **XfwMetaInfo**: 库元信息结构
2. **XfwExportedFunction**: 导出函数结构
3. **XfwLexer**: 词法分析器（继承自ModLexer）
4. **XfwParser**: 语法分析器
5. **XfwSystem**: 库管理系统
   - 加载库文件
   - 注册导出函数
   - 函数查找和验证

---

## 三、文件组织

### 3.1 推荐目录结构

```
project/
├── main.xf           # 主程序
├── libs/             # xfw库文件目录
│   ├── math_utils.xfw
│   └── str_utils.xfw
├── styles/           # XSS样式文件目录
│   ├── default.xss
│   └── animation_test.xss
└── mods/             # xfmod文件目录
    └── custom.xfmod
```

### 3.2 文件扩展名

| 扩展名 | 用途 |
|--------|------|
| `.xf` | xfawaPL源代码 |
| `.xfw` | xfw库文件 |
| `.xfmod` | xfmod模块文件 |
| `.xss` | XSS样式文件 |

---

## 四、注意事项

### 4.1 XSS动画

1. 动画参数只能在样式块中出现
2. 动画从上往下依次执行
3. 动画完成后自动停止
4. 动画单位为像素

### 4.2 xfw库

1. 导出函数必须有命名空间
2. 不能使用保留命名空间
3. 不能使用多级命名空间
4. 内部函数仅在库内部可见
5. 库文件建议放在`libs/`目录

---

## 五、示例文件

本更新包含以下示例文件：

1. `examples/animation_test.xss` - XSS动画参数测试
2. `libs/math_utils.xfw` - 数学工具库
3. `libs/str_utils.xfw` - 字符串工具库
4. `examples/test_xfw_usage.xf` - xfw库使用示例

---

## 六、开发约束

根据开发约束规则，此更新涉及底层功能添加：

- ✅ 已向用户汇报并获同意
- ✅ 已在测试环境中验证
- ✅ 已更新版本号
- ✅ 已创建测试文件

---

**更新时间**: 2026-06-08
**开发者**: xfawa
