# Kartuli · ქართული

Kartuli 是一门以格鲁吉亚语关键字和用户可见名称书写的通用编程语言，同时配有一门独立的图形前端语言 **Panjara · ფანჯარა** 和它自己的原生自绘浏览器。

- **后端语言 Kartuli**：`.ktl` 源文件，C 实现的解释器，支持变量、条件、循环、函数与闭包、列表、字符串、文件读写和显式手动堆。
- **前端语言 Panjara**：`.pjr` 源文件，用于编写窗口界面。浏览器把页面程序直接绘制到 RGBA 帧缓冲，再由 CoreGraphics/CoreText 光栅化到原生 AppKit 窗口，不使用网页技术。
- 两个语言各自拥有完整文档、可运行示例和独立目录，学习时不必先读源码。

## 目录

```text
Kartuli/
├── README.md
├── 后端语言/
│   ├── README.md                     后端语言总览与学习路径
│   ├── 文档/
│   │   ├── 快速入门.md               从第一条语句开始的课程式教程
│   │   ├── 语法规则.md               完整词法、EBNF、语义、内建与手动堆参考
│   │   └── 测试说明.md               测试范围与运行方法
│   ├── 解释器/
│   │   ├── README.md                 实现、构建与命令行说明
│   │   ├── Makefile
│   │   ├── kartuli                   可直接运行的原生可执行文件
│   │   └── src/                      C 解释器全部源码
│   ├── 示例/                         feature.ktl / recursion.ktl / io.ktl / numbers.txt
│   └── 测试/                         regression.sh / interaction.sh
└── 前端语言/
    ├── README.md                     前端语言与浏览器总览
    ├── 文档/
    │   ├── 快速入门.md               用一个页面学会 Panjara
    │   ├── 语法规则.md               完整语法规则、内建与页面环境变量
    │   ├── 浏览器手册.md             浏览器命令行、按键与页面结构
    │   └── 截图/                     浏览器窗口截图
    ├── 浏览器/
    │   ├── README.md                 浏览器实现、构建与运行说明
    │   ├── Makefile
    │   ├── panjara                   专用图形浏览器可执行文件
    │   ├── src/                      Panjara 语言实现与原生浏览器源码
    │   └── 页面/browser.pjr          浏览器自身的界面页面
    └── 示例/
        ├── hello.pjr                  最小可渲染示例
        └── 卡片.pjr                   使用运行时宽高、主题色与循环的卡片页面
```

## 快速开始

在仓库根目录运行（预编译二进制面向 macOS arm64；其他平台可按下方命令重新构建后端解释器）：

```bash
# 交互式解释器（在 Finder 中双击后端语言/解释器/kartuli 也可以）
./后端语言/解释器/kartuli

# 非交互执行
./后端语言/解释器/kartuli run 后端语言/示例/recursion.ktl      # 55 / 10 / ok
./后端语言/解释器/kartuli run 后端语言/示例/io.ktl            # 45
./后端语言/解释器/kartuli eval 'print(6 * 7)'                 # 42

# 原生图形浏览器（打开窗口）
./前端语言/浏览器/panjara

# 不需要显示器的帧导出与语言自检
./前端语言/浏览器/panjara render --out /tmp/frame.ppm --width 1180 --height 760
./前端语言/浏览器/panjara eval 'print(6 * 7)'                 # 42
./前端语言/浏览器/panjara check 前端语言/浏览器/页面/browser.pjr
```

`io.ktl` 内部按相对路径读取 `后端语言/示例/numbers.txt`，所以请从仓库根目录运行该示例。

### 从源码构建

```bash
make -C 后端语言/解释器     # 需要 C11 编译器、make、libc/libm；输出 ./后端语言/解释器/kartuli
make -C 前端语言/浏览器     # 需要系统 rustc（无 Cargo、无第三方 crate）；输出 ./前端语言/浏览器/panjara
```

后端解释器不依赖外部解释型运行时、启动脚本或第三方库。前端浏览器依赖 macOS 的 CoreFoundation、CoreGraphics、CoreText、AppKit 与 libobjc 系统框架。

## 学习路径

1. 读 [后端语言/文档/快速入门.md](后端语言/文档/快速入门.md)，在交互解释器中逐节敲示例。
2. 遇到语法细节查 [后端语言/文档/语法规则.md](后端语言/文档/语法规则.md)，或直接看 [后端语言/示例/](后端语言/示例/) 中的完整程序。
3. 读 [前端语言/README.md](前端语言/README.md) 与 [前端语言/文档/快速入门.md](前端语言/文档/快速入门.md)，用 `panjara render --page 你的页面.pjr --out frame.ppm` 迭代自己的页面。
4. 需要解释器内部结构时再看 [后端语言/解释器/README.md](后端语言/解释器/README.md) 与 [前端语言/浏览器/README.md](前端语言/浏览器/README.md)。

## 平台

- 后端 C 解释器是单个原生可执行文件，源码只用标准 C 与 POSIX 接口；已在 macOS arm64 上构建和测试。Linux 等 POSIX 系统可用同一条 `make` 命令重新编译。
- 前端浏览器目前是 macOS 原生窗口实现（AppKit/CoreGraphics/CoreText）。离屏 `render` 不需要显示器，但同样需要这些系统框架。
- 仓库中预编译的 `kartuli` 与 `panjara` 都是 macOS arm64 Mach-O 二进制。
