//! Panjara — Kartuli's independent self-drawn graphical frontend language.
//!
//! Compiled with rustc only (no Cargo, no crates).  It has its own lexer and
//! parser (`parser.rs`), evaluator (`eval.rs`), pixel canvas (`canvas.rs`),
//! RGBA/CoreGraphics self-drawn renderer (`gfx.rs`) and native-window browser
//! (`browser.rs`).  No terminal UI, HTML, CSS, JavaScript or WebView is used.

#![allow(dead_code)]

mod browser;
mod canvas;
mod eval;
mod gfx;
mod parser;

use browser::{
    apply_keys, compile_page, decode_keys, App, Page, DEFAULT_HEIGHT, DEFAULT_WIDTH,
};
use canvas::Canvas;
use eval::run_program;
use std::env;
use std::fs;
use std::process;

#[derive(Default)]
struct Options {
    width: Option<usize>,
    height: Option<usize>,
    page: Option<String>,
    keys: String,
    out: Option<String>,
    example: Option<usize>,
}

fn parse_options(args: &[String]) -> Result<Options, String> {
    let mut opts = Options::default();
    let mut i = 0usize;
    while i < args.len() {
        let arg = args[i].as_str();
        match arg {
            "--width" | "--height" => {
                i += 1;
                if i >= args.len() {
                    return Err(format!("{} needs a number", arg));
                }
                let value = args[i]
                    .parse::<usize>()
                    .map_err(|_| format!("{} must be a positive integer, got '{}'", arg, args[i]))?;
                if value == 0 {
                    return Err(format!("{} must be greater than zero", arg));
                }
                if arg == "--width" {
                    opts.width = Some(value);
                } else {
                    opts.height = Some(value);
                }
            }
            "--page" => {
                i += 1;
                if i >= args.len() {
                    return Err("--page needs a file path".to_string());
                }
                opts.page = Some(args[i].clone());
            }
            "--keys" => {
                i += 1;
                if i >= args.len() {
                    return Err("--keys needs a value".to_string());
                }
                opts.keys = args[i].clone();
            }
            "--out" => {
                i += 1;
                if i >= args.len() {
                    return Err("--out needs a file path".to_string());
                }
                opts.out = Some(args[i].clone());
            }
            "--example" => {
                i += 1;
                if i >= args.len() {
                    return Err("--example needs a number".to_string());
                }
                let value = args[i]
                    .parse::<usize>()
                    .map_err(|_| format!("--example must be a positive integer, got '{}'", args[i]))?;
                if value == 0 || value > browser::EXAMPLES.len() {
                    return Err(format!(
                        "--example {} is out of range (1..={})",
                        value,
                        browser::EXAMPLES.len()
                    ));
                }
                opts.example = Some(value);
            }
            other => {
                if other.starts_with('-') {
                    return Err(format!("unknown option '{}'", other));
                }
                return Err(format!("unexpected argument '{}'", other));
            }
        }
        i += 1;
    }
    Ok(opts)
}

fn parse_error_line(line: usize, message: &str) -> String {
    format!("Panjara error [line {}]: {}", line, message)
}

fn load_page(path: Option<&str>) -> Result<Page, String> {
    match path {
        Some(path) => {
            let source = fs::read_to_string(path)
                .map_err(|e| format!("cannot read page '{}': {}", path, e))?;
            compile_page(&source, path).map_err(|e| parse_error_line(e.line, &e.message))
        }
        None => compile_page(browser::PAGE_SOURCE, "页面/browser.pjr")
            .map_err(|e| parse_error_line(e.line, &e.message)),
    }
}

fn print_help() {
    println!("Panjara (ფანჯარა) — the independent self-drawn graphical frontend language of Kartuli");
    println!();
    println!("Usage (run from 前端语言/浏览器/, or prefix with that path):");
    println!("  panjara                              open the native graphical browser window");
    println!("  panjara browser [--page FILE] [--width N --height N] [--example N]");
    println!("  panjara render --out FILE [--width N --height N] [--page FILE] [--keys TEXT] [--example N]");
    println!("  panjara eval 'PROGRAM'");
    println!("  panjara check FILE");
    println!("  panjara pages");
    println!("  panjara --help");
    println!();
    println!("'render' evaluates the page into an RGBA frame buffer and writes a PPM image;");
    println!("it needs no window or display.  'browser' opens a native NSWindow, handles keys");
    println!("and repaints every frame by evaluating 页面/browser.pjr.  The page paints every");
    println!("visible pixel with the self-drawn CoreGraphics/CoreText engine; nothing uses");
    println!("HTML, CSS, JavaScript, a WebView or a terminal.  --keys accepts");
    println!("\\n \\t \\b \\e \\\\ \\uXXXX \\u{{...}} and replays those keys before a frame is rendered.");
}

fn cmd_browser(args: &[String]) -> i32 {
    let opts = match parse_options(args) {
        Ok(o) => o,
        Err(e) => {
            eprintln!("browser: {}", e);
            return 2;
        }
    };
    if let Some(out) = &opts.out {
        eprintln!("browser: --out '{}' is only accepted by 'render'", out);
        return 2;
    }
    if !opts.keys.is_empty() {
        eprintln!("browser: --keys is accepted by 'render' for off-screen replay, not by the window");
        return 2;
    }
    let page = match load_page(opts.page.as_deref()) {
        Ok(page) => page,
        Err(e) => {
            eprintln!("{}", e);
            return 1;
        }
    };
    let mut app = App::new();
    if let Some(n) = opts.example {
        app.load_example(n - 1);
    }
    let width = opts.width.unwrap_or(DEFAULT_WIDTH);
    let height = opts.height.unwrap_or(DEFAULT_HEIGHT);
    browser::launch(page, width, height)
}

fn cmd_render(args: &[String]) -> i32 {
    let opts = match parse_options(args) {
        Ok(o) => o,
        Err(e) => {
            eprintln!("render: {}", e);
            return 2;
        }
    };
    let out = match &opts.out {
        Some(out) => out.clone(),
        None => {
            eprintln!("render: --out is required");
            return 2;
        }
    };
    let page = match load_page(opts.page.as_deref()) {
        Ok(page) => page,
        Err(e) => {
            eprintln!("{}", e);
            return 2;
        }
    };
    let mut app = App::new();
    if let Some(n) = opts.example {
        app.load_example(n - 1);
    }
    let keys = match decode_keys(&opts.keys) {
        Ok(keys) => keys,
        Err(e) => {
            eprintln!("render: {}", e);
            return 2;
        }
    };
    apply_keys(&mut app, &keys);
    let width = opts.width.unwrap_or(DEFAULT_WIDTH);
    let height = opts.height.unwrap_or(DEFAULT_HEIGHT);
    let canvas = match app.draw(&page, width, height) {
        Ok(canvas) => canvas,
        Err(e) => {
            eprintln!("{}", e);
            return 1;
        }
    };
    match canvas.save_ppm(&out) {
        Ok(()) => 0,
        Err(e) => {
            eprintln!("render: cannot write '{}': {}", out, e);
            1
        }
    }
}

fn cmd_eval(args: &[String]) -> i32 {
    if args.is_empty() {
        eprintln!("eval: usage: panjara eval 'PROGRAM'");
        return 2;
    }
    let source = args.join(" ");
    let program = match parser::parse(&source) {
        Ok(p) => p,
        Err(e) => {
            eprintln!("{}", parse_error_line(e.line, &e.message));
            return 1;
        }
    };
    let app = App::new();
    let mut canvas = Canvas::new(DEFAULT_WIDTH, DEFAULT_HEIGHT);
    let mut print_out = String::new();
    let result = run_program(
        &program,
        &mut canvas,
        app.globals(DEFAULT_WIDTH, DEFAULT_HEIGHT),
        &mut print_out,
    );
    print!("{}", print_out);
    match result {
        Ok(_) => 0,
        Err(e) => {
            eprintln!("{}", parse_error_line(e.line, &e.message));
            1
        }
    }
}

fn cmd_check(args: &[String]) -> i32 {
    if args.len() != 1 {
        eprintln!("check: usage: panjara check FILE");
        return 2;
    }
    let path = &args[0];
    let source = match fs::read_to_string(path) {
        Ok(s) => s,
        Err(e) => {
            eprintln!("check: cannot read '{}': {}", path, e);
            return 1;
        }
    };
    match parser::parse(&source) {
        Ok(program) => {
            println!("ok: {} top-level statement(s)", program.len());
            0
        }
        Err(e) => {
            eprintln!("{}", parse_error_line(e.line, &e.message));
            1
        }
    }
}

fn main() {
    let args: Vec<String> = env::args().collect();
    let code = if args.len() == 1 {
        cmd_browser(&[])
    } else {
        match args[1].as_str() {
            "--help" | "-h" | "help" => {
                print_help();
                0
            }
            "browser" => cmd_browser(&args[2..]),
            "render" => cmd_render(&args[2..]),
            "eval" => cmd_eval(&args[2..]),
            "check" => cmd_check(&args[2..]),
            "pages" => {
                println!("browser    embedded    页面/browser.pjr");
                println!("           self-drawn RGBA window page (Panjara runtime-state driven)");
                0
            }
            other if other.starts_with('-') => cmd_browser(&args[1..]),
            other => {
                eprintln!("unknown command '{}'", other);
                eprintln!("try: panjara --help");
                2
            }
        }
    };
    process::exit(code);
}
