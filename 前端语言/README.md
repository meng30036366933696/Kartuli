# Panjara · ფანჯარა — Kartuli 的图形前端语言

**Panjara**（ფანჯარა，格鲁吉亚语“窗口”）是 [Kartuli 后端语言](../后端语言/README.md) 的**独立图形前端语言**：源文件扩展名 `.pjr`，有自己的词法、递归下降语法、AST、求值器、值模型、内建函数与错误格式。

页面程序是命令式程序：变量、条件、循环、递归函数、列表和字符串算出像素坐标、颜色与字宽，然后直接调用 `fill_rounded`、`gradient`、`shadow`、`text` 等绘制内建。每个可见像素都来自 Panjara 页面，画进本地 RGBA 帧缓冲；原生浏览器再用 CoreGraphics/CoreText 把形状和字形光栅化到同一帧，并通过 AppKit `NSWindow` 显示或导出 PPM。这里没有 HTML、CSS、JavaScript、WebView，也没有字符终端界面。

![Panjara 自绘图形浏览器窗口（1180×760）](文档/截图/浏览器窗口.png)

另两张实际帧：[运行递归示例](文档/截图/运行递归示例.png)、[帮助浮层](文档/截图/帮助浮层.png)。

## 目录

```text
前端语言/
├── README.md                    本文件
├── 文档/
│   ├── 快速入门.md              从第一个页面开始学 Panjara
│   ├── 语法规则.md              词法、EBNF、值/作用域、函数、全部内建、页面环境变量
│   ├── 浏览器手册.md            浏览器命令行、按键、窗口状态与页面制作
│   └── 截图/                    三个浏览器窗口的实际导出帧
├── 浏览器/
│   ├── README.md                浏览器实现与构建说明
│   ├── Makefile                 rustc 构建规则（无 Cargo、无第三方 crate）
│   ├── panjara                  预编译的 macOS arm64 浏览器可执行文件
│   ├── src/                     parser、eval、canvas、gfx、browser、main
│   └── 页面/browser.pjr         浏览器自身界面的 Panjara 页面（编译时内嵌）
└── 示例/
    ├── hello.pjr                可直接渲染的最小示例页
    └── 卡片.pjr                 使用运行时 w/h、主题色和循环的卡片示例页
```

## 运行

在仓库根目录（或先 `cd 前端语言/浏览器`，把 `./前端语言/浏览器/panjara` 简写为 `./panjara`）：

```bash
./前端语言/浏览器/panjara                              # 打开原生图形浏览器窗口（默认 1180×760）
./前端语言/浏览器/panjara browser --example 2          # 以第二个示例启动
./前端语言/浏览器/panjara render --out frame.ppm --width 1180 --height 760
./前端语言/浏览器/panjara render --out rec.ppm --example 2 --keys '\u10d2\u10d0\u10e8\u10d5\u10d4\u10d1\u10d0\n'
./前端语言/浏览器/panjara render --out hello.ppm --page 前端语言/示例/hello.pjr --width 900 --height 620
./前端语言/浏览器/panjara eval 'print(6 * 7)'           # 42
./前端语言/浏览器/panjara check 前端语言/浏览器/页面/browser.pjr
./前端语言/浏览器/panjara --help
```

`render` 写 **PPM（P6）**；`--keys` 接受 `\n \t \b \e \\ \uXXXX \u{...}` 转义，`--example N` 选择内嵌示例，`--page FILE` 换用任意 `.pjr` 页面。`./后端语言/解释器/kartuli browser ...` 与 `... render ...` 是到同一浏览器的便利委托。

浏览器是原生程序，使用 Rust 与 macOS 系统框架构建（`make -C 前端语言/浏览器`，只需 `rustc`，没有 Cargo 或第三方 crate）；它不依赖外部启动脚本。Kartuli 的状态、源码、输出、命令行、编辑缓冲和主题颜色通过一组固定的**运行时变量**（`w`、`h`、`source`、`output`、`mode`、`accent` 等）传给页面，页面每帧重新求值并画出一整帧。完整列表见 [文档/语法规则.md](文档/语法规则.md) 第 6 节。

## 浏览器里能做什么

- 顶栏：`ქ` 标记、`Kartuli` 品牌、副标题和右上角地址胶囊（`panjara://kartuli/example/N` 或编辑时的 `scratch`）；
- 工具行与左侧卡片：示例列表、本地命令表、语法速览；
- 主源码面板：带行号的 Kartuli 源码与关键字/注释/字符串/数字着色；
- 输出面板：`გამოსავალი` / 出错时 `შეცდომა`，错误时显示带行号的 stderr 文本；
- 底部命令栏与状态行：输入 `გაშვება`、`მაგალითი N`、`გასუფთავება`、`დახმარება`、`რედაქტირება`、`გასვლა`；
- `გაშვება` 会用 `eval` 子命令调用仓库中的 C 解释器 `后端语言/解释器/kartuli`，把 stdout 与 stderr 读回页面。可通过环境变量 `KARTULI` 指定解释器路径；
- 帮助浮层与编辑模式：浏览器窗口内的所有内容（包括帮助与编辑器）都由 `页面/browser.pjr` 绘制。

按键与状态机细节见 [文档/浏览器手册.md](文档/浏览器手册.md)。

## 学习与文档

| 文档 | 内容 |
|---|---|
| [文档/快速入门.md](文档/快速入门.md) | 从 `clear`/`fill` 到循环、函数和 `text`/`wrap` 的渐进教程；每个示例可直接渲染 |
| [文档/语法规则.md](文档/语法规则.md) | 完整语法规则：词法与 EBNF、优先级、值与作用域、内建函数签名、图片颜色/字体约定、运行时变量、错误与限制 |
| [文档/浏览器手册.md](文档/浏览器手册.md) | `panjara` 的全部命令、按键表、窗口状态机、页面布局与截图复现 |
| [浏览器/README.md](浏览器/README.md) | 源码职责、构建、页面内嵌方式、运行后的帧导出 |
| [示例/hello.pjr](示例/hello.pjr) | 可直接用 `render --page` 渲染的最小页面 |

## 它与 Kartuli 后端的分工

| | Kartuli 后端语言 | Panjara 前端语言 |
|---|---|---|
| 用途 | 通用程序、计算、文本文件、手动堆 | 像素级界面布局与绘制：算坐标、颜色和字宽，直接画 RGBA |
| 扩展名 | `.ktl` | `.pjr` |
| 块与注释 | `დასასრული`、`//` | `{ }`、`#` |
| 数值 | `num` 双精度 + 位运算 `int` | 只有 `i64` 整数；没有 `**` 和位运算 |
| 函数 | 一等值（λ、闭包）、顶层提升、按实参个数重载 | 仅具名函数；没有提升、没有重载、函数不是值、没有闭包 |
| 入口 | `后端语言/解释器/kartuli` | `前端语言/浏览器/panjara` |

两门语言各有独立的 parser/evaluator，互不复用源码；浏览器里的“运行”只是把源码交给 C 解释器执行，不是在浏览器内再实现一遍 Kartuli。
