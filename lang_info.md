# xfawa语言信息文件
## 介绍
- xfawa语言是无标准库语言，标准库由编译器内包含
- xfawa语言的最终目标是零依赖编译
- xfawa语言语法设计是无分号设计
- xfawa语言的函数入口是名称，main名称有特殊意义，main名称就是其他语言的main入口

## 版本信息

### 版本号规则

- xfawaPL 版本号规则是：1.0.0-alpha.0 （<主版本号> <次版本号> <修订号> <版本标识> <序列号>）
- 1 代表主版本号。意味着他必须要有大的改动和破坏性更改才能加一，这代表不会向下兼容，请谨慎更新
- 0 代表次版本号，当以向下兼容的方式添加了新的功能时加一，这代表是功能性更新，不会有破坏性更新和不向下兼容的情况，可以放心更新
- 0 代表修订号，当进行向下兼容的，问题修复时，此数字加一，这代表不会有功能性更新，只解决一些问题
- -alpha 代表预发布版本标签，它是一个不稳定的，用于内部或早期用户预览的开发阶段标识，每一个正式版本发布前都会经过这个阶段，常见标识分别有：-alpha -beta -rc 另外 xfawaPL 还有特殊的版本标签，比如愚人节版本标签的三大天王：-fool -joke -prank 不过愚人节版本版本号是完全随机的，有可能是纯数字没有版本表示
- 0 代表序列号，从 0 开始，到下一个阶段，比如alpha到beta后就会清零序列号，直到正式版发布
- 正式版版本号：1.0.0
- alpha阶段版本号：1.0.0-alpha.0
- beta阶段版本号：1.0.0-beta.0
- 别称叫法：比如 1.0.0-alpha.4 在上述说到过，在：-alpha -beta -rc 等阶段是只能动序列号，0 代表第一个alpha版本，刚开始比如的 1.0.0-alpha.4 就是第五个alpha版本，所以也可以叫 alpha5 当然，这是特殊叫法一般在公开内容只会说 1.0.0-alpha.0 在内部内容除了 1.0.0-alpha.0 这个叫法之外，还可以叫alpha1，以此内推。
- <主版本号> <次版本号> <修订号> <版本标识> <序列号>

### LLVM 后端
- **编译器版本**: 1.0.0-a.17
- **Mods识别内核版本**: mods-a-1.0.3
- **主文件**: src/main.cpp
- **状态**: 持续维护

### C 后端
- **编译器版本**: 1.0.0-a.3
- **主文件**: xfawac0.c
- **状态**: 已移除，请忽略

### 代码示例
``` 代码块定义 
#your_block_name {

}
```
``` 函数定义（需要在代码块内）
#your_block_name {
    fn main() {

    }
}
```
注：一个代码块不能定义两个函数，后续可能会开放，如果现在想定义另外函数，只能在定义的第一个函数内定义
``` print示例
#your_block_name {
    fn main() {
       print("hello")
    }
}
```
``` 变量声明（显式类型）
#your_block_name {
    fn main() {
        int a = 1
        long b = 123456789
        float c = 3.14
        bool d = true
        string e = "hello"
    }
}
```
``` 变量声明（隐式类型，会产生编译警告）
#your_block_name {
    fn main() {
        a = 1
    }
}
```
``` input输入函数
#your_block_name {
    fn main() {
        print("Enter int:")
        int i = input()
        print("You entered: " + i)
        
        print("Enter float:")
        float f = input()
        print("Float: " + f)
        
        print("Enter string:")
        string s = input()
        print("String: " + s)
    }
}
```
``` if/else示例
#your_block_name {
    fn main() {
        int a = 1
        int b = 2

        if b > a {
            print("b 大于 a")
        }
        else {
            print("b 不大于 a")
        }
    }
}
```
``` else if示例
#your_block_name {
    fn main() {
        int score = 85
        
        if score >= 90 {
            print("优秀")
        }
        else if score >= 80 {
            print("良好")
        }
        else if score >= 60 {
            print("及格")
        }
        else {
            print("不及格")
        }
    }
}
```
``` 逻辑运算符
#your_block_name {
    fn main() {
        bool a = true
        bool b = false
        
        if a and b {
            print("both true")
        }
        
        if a or b {
            print("at least one true")
        }
        
        if !b {
            print("b is false")
        }
    }
}
```
``` 数组定义
#your_block_name {
    fn main() {
        int a = [1, 2, 3]
        int b = [1...5]
    }
}
```
``` 数组索引
#your_block_name {
    fn main() {
        int a = [1, 2, 3]
        print(a[0])
        print(a[-1])
    }
}
```
``` 数组范围语法糖
#your_block_name {
    fn main() {
        int a = [1...5]
        int b = [10...15]
    }
}
```
``` for-in 循环
#your_block_name {
    fn main() {
        int a = [1, 2, 3, 4, 5]
        for i in a {
            print(i)
        }
    }
}
```
``` while循环
#your_block_name {
    fn main() {
        int a = 0
        while (a < 10) {
            print("循环：")
            print(a)
            a = a + 1
        }
    }
}
```
``` 函数返回值
#your_block_name {
    fn add(int a, int b) {
        return a + b
    }
    
    fn main() {
        int result = add(3, 5)
        print(result)
    }
}
```
``` 字符串拼接
#your_block_name {
    fn main() {
        string name = "xfawa"
        int version = 16
        print("Language: " + name + ", Version: " + version)
    }
}
```
``` window原生窗口示例
#your_block_name {
    fn main() {
        window {
            width: 420
            height: 260
            title: "xfawa window"
            color: red
        }
    }
}
```
``` window样式导入
#your_block_name {
    fn main() {
        window {
            width: 420
            height: 260
            title: "Styled Window"
            color: white
            style: "theme.xss"
        }
    }
}
```
``` window子块示例
#your_block_name {
    fn main() {
        window {
            width: 400
            height: 300
            title: "Demo"
            
            text {
                x: 10
                y: 10
                content: "Hello World"
            }
            
            button {
                x: 10
                y: 50
                width: 100
                height: 30
                text: "Click Me"
                print("Button clicked!")
            }
            
            box {
                x: 10
                y: 100
                width: 200
                height: 100
                id: "output"
            }
            
            input {
                x: 10
                y: 220
                width: 200
                height: 30
                id: "user_input"
                var: "userInput"
            }
        }
    }
}
```

## XSS样式文件
XSS（xfawa Style Sheet）是 xfawa 语言的窗口样式文件格式，用于定义窗口组件的外观。
``` XSS文件示例 (theme.xss)
button {
    background-color: #336699;
    text-color: white;
    border-radius: 5;
    border-width: 1;
    border-color: #1a3a5c;
}
```
### 支持的样式属性
| 属性 | 说明 | 示例值 |
|------|------|--------|
| background-color | 背景颜色 | `#336699` 或 `red` |
| text-color | 文字颜色 | `white` 或 `#ffffff` |
| border-radius | 圆角半径 | `5` |
| border-width | 边框宽度 | `1` |
| border-color | 边框颜色 | `#1a3a5c` |

## mods识别内核
mods（Xfawa Mods）是 xfawa 语言的扩展语法系统，允许用户自定义语法和修改现有语法。

### 版本号规则
| 组成部分 | 说明 | 示例 |
|----------|------|------|
| mods名称 | 固定为mods | `mods` |
| 版本标识 | alpha为a，beta为b，正式版无标识 | `a` |
| 主版本号 | 不向下兼容的大版本更新 | `1` |
| 次版本号 | 向下兼容的功能更新 | `0` |
| 修订号 | Bug修复的小版本 | `2` |

当前版本：`mods-a-1.0.3`

## mod文件（.xfmod）
mod文件用于扩展 xfawa 语言语法，支持添加新语法和修改现有语法。

### 添加语法
使用 `@add` 指令添加新语法，最高支持256个自定义语法。
``` mod文件示例 (custom.xfmod)
#add {
    @add {
        name: prob
        syntax: prob0 <min_value>% <max_value>% { <action> }
        logic:
        a = rnd[<min_value>...<max_value>]
        b = rnd[1...100]

        if b < a {
            <action>
        }
    }
}
```

### 修改语法
通过定义函数并使用 `=>` 映射来修改现有关键字。
``` 修改关键字示例 (rename.xfmod)
#mod_test {
    fn mod() {
        "if" => "wiw"
        "print" => "pr"
        "else" => "bv"
    }
}
```

### 使用mod文件
``` 在xf代码中导入mod
#your_block_name {
    @import "custom.xfmod"
    
    fn main() {
        prob0 10% 50% {
            print("随机事件触发!")
        }
    }
}
```

| 指令 | 说明 | 参数 |
|------|------|------|
| @add | 添加新语法 | name, syntax, logic |
| @import | 导入mod文件 | mod文件路径 |

**备注**：如果编译的代码没有导入mod，编译器会跳过mod检查步骤直接编译。
