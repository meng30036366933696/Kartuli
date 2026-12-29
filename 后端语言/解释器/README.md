# Kartuli C 解释器

`kartuli` 是 Kartuli 语言的唯一解释器实现，全部由 C 编写：词法、语法、AST、值模型、环境与求值器、内建函数、手动堆、命令行与交互 REPL 都在这一个原生可执行文件中。构建只需要 C11 编译器、`make`、libc 与 libm。

预编译的 [`kartuli`](kartuli) 面向 macOS arm64。其它 POSIX 平台可在本目录执行 `make` 重新生成。

## 构建与运行

```bash
# 在本目录（后端语言/解释器）中
make                         # 生成 ./kartuli；使用 -Wall -Wextra -Wpedantic -Werror
./kartuli                    # 进入交互 REPL；在 Finder 中双击也是这个入口
./kartuli run ../示例/recursion.ktl
./kartuli eval 'print(6 * 7)'
```

从仓库根目录则使用 `./后端语言/解释器/kartuli ...`。语言课程和完整规约见 [../文档/快速入门.md](../文档/快速入门.md)、[../文档/语法规则.md](../文档/语法规则.md)。

## 命令行

| 命令 | 作用 |
|---|---|
| `./kartuli`、`./kartuli repl`、`./kartuli -i`、`./kartuli --interactive` | 进入交互 REPL |
| `./kartuli run FILE` | 读取并执行 UTF-8 源文件 |
| `./kartuli eval 'SOURCE'` | 执行源码；多个命令行参数以一个空格连接 |
| `./kartuli examples` | 列出内嵌示例名称 |
| `./kartuli --help` / `--version` | 帮助 / 版本 |
| `./kartuli browser ...` / `render ...` | 委托仓库中的 Panjara 浏览器（也可直接用 `前端语言/浏览器/panjara`） |

源码文件读取失败退出 1；词法、语法或运行时语言错误退出 1；缺参数或未知子命令退出 2；成功退出 0。语言错误统一写 stderr，格式为：

```text
Kartuli error [line N]: 说明
```

## 交互 REPL

- 无参数启动。标准输入是终端时显示横幅与提示符：`kartuli› ` 等待新输入，`... ` 表示上一输入还有未闭合的块、括号或运算符。stdin 被重定向/管道时同样逐行解析，但不显示提示符。
- 每次回车把当前缓冲当作一个独立顶层程序解析；未完成就继续读行。成功的输入执行后清空缓冲；语法/运行时错误不会退出 REPL，后面的输入照常执行。
- 变量、命名函数、λ 闭包和手动堆在输入之间保留。错误行号按当前输入块计数，步数预算每次输入重置。
- 以 `:` 开头的行是本地命令：`:help`、`:examples`、`:version`、`:clear`（丢弃未完成缓冲并清空输出缓冲）、`:exit` / `:quit`（丢弃未完成缓冲后退出）。未知命令只打印提示，不计为语言错误。Ctrl-D 退出；若此时缓冲未完成会按 EOF 错误处理。
- 不支持方向键历史或行内编辑，终端自身提供退格和回显。

更多边界示例见 [../文档/语法规则.md](../文档/语法规则.md) 第 1、8、9 节。

## 源码结构

```text
src/
├── kartuli.h       公共接口：Token、AST、Value、Env、Runtime、Value/Error 等类型
├── lexer.c         UTF-8 词法：关键字/标识符、数字、字符串转义、行号、运算符
├── parser.c        递归下降语句解析 + 优先级爬升表达式解析
├── value.c         引用计数 Str/List/Function/Overload 与词法环境
├── runtime.c       求值器、调用/重载、错误、格式化、字符串/数字内建运算基础
├── builtins.c      全部内建函数（I/O、数值、列表、字符串、高阶函数、手动堆）
├── case_tables.c   编译进程序的 Unicode 完整大小写映射表（Unicode 15.1 数据）
├── utf8.c          UTF-8 校验/编解码、码点计数、空白裁剪
├── util.c          Arena、动态字节缓冲、诊断格式化
└── main.c          命令行、示例列表、Panjara 委托、交互 REPL
```

### 实现要点

- **值模型**：`Value` 是带标签的联合体；`Str`、`List`、`Function`、`Overload` 使用引用计数。字符串是不可变值，列表是可变引用值，函数捕获定义时的词法环境。AST 与名字在解释器生命期的 Arena 中分配，使 REPL 中保存的函数/闭包可以跨输入继续使用。
- **环境**：每个环境是开放寻址哈希表，带父环境指针。函数调用创建父环境为闭包环境的新环境；`if`/`while`/`for` 不另开作用域。
- **顶层函数**：在执行顶层语句前统一登记，同名函数组成重载集合，按实参个数选择（后者覆盖先者）。具体规则见语法文档。
- **数字**：普通数值为 `double`（标签 `num`）；位运算产生 `int64_t`（标签 `int`）并按二进制补码回绕。数字字面量解析、格式化与错误位置见 `runtime.c` 的 `rt_parse_number`、`rt_arith`、`rt_binary`、`value_format`。
- **手动堆**：`Runtime.heap` 是按句柄索引的槽数组，句柄从 1 开始单调增加且不复用；不是原生地址，也没有指针算术。
- **错误**：运行时用 `rt_error` 写入行号与消息并 `longjmp` 回最近的 `runtime_execute`；错误前已捕获的输出会先写出。解释器不会因语言错误而崩溃。
- **Unicode**：输入按 UTF-8 严格校验；标识符的字符类别与大小写映射由程序内表和系统 UTF-8 locale 处理，不依赖外部脚本。
- **限制**：每个顶层程序 30,000,000 步；调用深度 600；`range` 最多 1,000,000 项。超过时给出正常的 `Kartuli error`。

## 测试

从仓库根目录运行：

```bash
./后端语言/测试/regression.sh      # 113 项：构建、解释器语义、CLI/REPL、Panjara 浏览器联调
./后端语言/测试/interaction.sh     # 42 项：管道/重定向、续行、REPL 命令、错误恢复、信号、CLI 交互
```

测试说明见 [../文档/测试说明.md](../文档/测试说明.md)。
