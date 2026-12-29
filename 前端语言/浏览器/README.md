# Panjara 浏览器

`panjara` 是 Panjara 语言的专用原生图形浏览器：它解析并求值 `.pjr` 页面程序，把页面画出的 RGBA 帧缓冲交给 CoreGraphics/CoreText 光栅化，再在 AppKit `NSWindow` 中显示或写成 PPM。窗口里的每一个像素（包括按钮、源码面板、帮助浮层和编辑区）都由 Panjara 页面 `页面/browser.pjr` 绘制。

预编译的 [`panjara`](panjara) 是 macOS arm64 可执行文件。构建只需系统 `rustc`（`--edition 2021 -O -D warnings`），没有 Cargo，也没有第三方 crate；图形接口通过项目自己的 FFI 调用 macOS 系统框架。

## 构建与运行

```bash
# 在本目录（前端语言/浏览器）
make                         # 用 rustc 生成 ./panjara
./panjara                    # 打开图形浏览器（默认 1180×760）
./panjara render --out /tmp/frame.ppm
./panjara eval 'print(6 * 7)'
./panjara check 页面/browser.pjr
```

从仓库根目录则使用 `./前端语言/浏览器/panjara ...`。要求在仓库根目录运行浏览器的“运行”示例时，才能让 `io.ktl` 按相对路径找到 `后端语言/示例/numbers.txt`。浏览器内的 `გაშვება` 通过 `eval` 子命令调用 Kartuli C 解释器；查找顺序是：环境变量 `KARTULI` → 可执行文件旁的 `kartuli` → `../../后端语言/解释器/kartuli` → 当前目录 `./kartuli`、`./后端语言/解释器/kartuli` → PATH 中的 `kartuli`。Kartuli 的 `browser`/`render` 子命令也会反向找到这里的 `panjara`。

## 源码结构

```text
浏览器/
├── Makefile
├── panjara               预编译的 macOS arm64 浏览器
├── 页面/browser.pjr      浏览器自身界面（编译时用 include_str! 内嵌进二进制）
└── src/
    ├── main.rs           命令行解析、Page 加载、render/eval/check/pages 子命令
    ├── parser.rs         Panjara 自己的 UTF-8 词法、递归下降语法与 AST
    ├── eval.rs           Panjara 自己的值模型、作用域、控制流、函数与全部内建
    ├── canvas.rs         i64 像素画布 API，0xAARRGGBB 颜色 → RGBA 帧缓冲
    ├── gfx.rs            自绘渲染与窗口：RGBA FrameBuffer、CoreGraphics、CoreText、AppKit、PPM
    └── browser.rs        浏览器运行时状态、键输入、kartuli 子进程、帧缓冲替换
```

- Panjara 的 `parser.rs` / `eval.rs` 与后端 Kartuli 的 C 词法/语法/求值器互不共享代码；语法规则独立维护在 [../文档/语法规则.md](../文档/语法规则.md)。
- `页面/browser.pjr` 在编译时内嵌，修改它后需要重新 `make`；开发时也可以用 `--page 文件` 直接加载外部页面试验。
- 浏览器内嵌的三份 Kartuli 示例来自 `../../后端语言/示例/feature.ktl`、`recursion.ktl`、`io.ktl`；修改示例后重新 `make` 才会进入浏览器。
- `gfx.rs` 使用自绘的 RGBA `FrameBuffer`。形状先用自己的绘制路径或 CoreGraphics 光栅化；字形用 CoreText 测量和绘制后也写进同一个帧缓冲，所以屏幕窗口和 `render` 导出的 PPM 逐像素一致。

## 常用命令

| 命令 | 作用 |
|---|---|
| `./panjara` / `./panjara browser [--example N] [--width W --height H]` | 打开原生浏览器窗口 |
| `./panjara render --out FILE [--width W --height H] [--page FILE] [--example N] [--keys TEXT]` | 离屏渲染并写出 PPM（P6） |
| `./panjara eval 'PROGRAM'` | 用默认画布/运行时变量求值一段 Panjara 程序并打印 `print` 输出 |
| `./panjara check FILE` | 只解析不执行，成功输出 `ok: N top-level statement(s)` |
| `./panjara pages` | 列出内嵌页面 |

完整参数、退出码和按键状态机见 [../文档/浏览器手册.md](../文档/浏览器手册.md)。页面的编写方法见 [../文档/快速入门.md](../文档/快速入门.md)；截图位于 [../文档/截图/](../文档/截图/)。
