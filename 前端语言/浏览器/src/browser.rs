//! The Panjara graphical browser: runtime state, keyboard and the native window.
//!
//! Every visible pixel is painted by the Panjara page (`页面/browser.pjr`)
//! into a fresh self-drawn `Canvas`; this file only holds browser state, reads
//! keys, copies the finished RGBA frame into the AppKit window and asks it to
//! redraw.  There is no terminal frontend, no HTML/CSS/JavaScript and no
//! WebView.  Selecting `გაშვება` runs the C interpreter binary
//! `后端语言/解释器/kartuli` as a child process.

use crate::canvas::Canvas;
use crate::eval::{run_program, Value};
use crate::gfx::{self, Color, Font, FrameBuffer, Key};
use crate::parser::{parse, ParseError, Stmt};
use std::cell::RefCell;
use std::collections::HashMap;
use std::env;
use std::path::PathBuf;
use std::process::{Command, Stdio};
use std::rc::Rc;

pub const PAGE_SOURCE: &str = include_str!("../页面/browser.pjr");
pub const DEFAULT_WIDTH: usize = 1180;
pub const DEFAULT_HEIGHT: usize = 760;
pub const PAGE_NAME: &str = "browser";

pub const EXAMPLES: [(&str, &str); 3] = [
    ("მაჩვენებლები", include_str!("../../../后端语言/示例/feature.ktl")),
    ("რეკურსია", include_str!("../../../后端语言/示例/recursion.ktl")),
    ("ფაილი", include_str!("../../../后端语言/示例/io.ktl")),
];

const fn pack(r: u8, g: u8, b: u8) -> u32 {
    0xFF00_0000 | ((r as u32) << 16) | ((g as u32) << 8) | (b as u32)
}

const C_BG_TOP: u32 = pack(9, 19, 33);
const C_BG_BOTTOM: u32 = pack(18, 36, 55);
const C_PANEL: u32 = pack(25, 46, 70);
const C_PANEL_ALT: u32 = pack(36, 64, 94);
const C_BORDER: u32 = pack(62, 96, 129);
const C_FG: u32 = pack(238, 244, 252);
const C_DIM: u32 = pack(149, 174, 201);
const C_ACCENT: u32 = pack(240, 150, 73);
const C_ACCENT2: u32 = pack(106, 198, 217);
const C_ACCENT3: u32 = pack(165, 141, 247);
const C_OK: u32 = pack(135, 215, 167);
const C_ERR: u32 = pack(255, 124, 124);
const C_CODEBG: u32 = pack(15, 28, 46);
const C_FIELD: u32 = pack(24, 49, 77);
const C_ON_ACCENT: u32 = pack(25, 17, 10);
const C_SELBG: u32 = C_ACCENT;
const C_SELFG: u32 = C_ON_ACCENT;

const CMD_RUN: &str = "გაშვება";
const CMD_EXAMPLE: &str = "მაგალითი";
const CMD_CLEAR: &str = "გასუფთავება";
const CMD_HELP: &str = "დახმარება";
const CMD_EDIT: &str = "რედაქტირება";
const CMD_QUIT: &str = "გასვლა";
const CMD_END_EDIT: &str = "დასასრული";

pub struct Page {
    pub name: String,
    pub source: String,
    pub program: Vec<Stmt>,
}

pub fn compile_page(source: &str, name: &str) -> Result<Page, ParseError> {
    Ok(Page {
        name: name.to_string(),
        source: source.to_string(),
        program: parse(source)?,
    })
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Mode {
    Normal,
    Help,
    Edit,
}

impl Mode {
    fn as_str(self) -> &'static str {
        match self {
            Mode::Normal => "normal",
            Mode::Help => "help",
            Mode::Edit => "edit",
        }
    }
}

pub struct App {
    pub example_index: usize,
    pub source: String,
    pub output: String,
    pub errmsg: String,
    pub command: String,
    pub mode: Mode,
    pub edit: String,
    pub status: String,
}

impl App {
    pub fn new() -> App {
        let source = EXAMPLES[0].1.trim_end_matches('\n').to_string();
        App {
            example_index: 0,
            source,
            output: String::new(),
            errmsg: String::new(),
            command: String::new(),
            mode: Mode::Normal,
            edit: String::new(),
            status: "მზადაა · შეიყვანე ბრძანება და დააჭირე Enter".to_string(),
        }
    }

    pub fn load_example(&mut self, index: usize) {
        if index >= EXAMPLES.len() {
            return;
        }
        self.example_index = index;
        self.source = EXAMPLES[index].1.trim_end_matches('\n').to_string();
        self.output.clear();
        self.errmsg.clear();
        self.command.clear();
        self.mode = Mode::Normal;
        self.edit.clear();
        self.status = format!("მაგალითი {}: {}", index + 1, EXAMPLES[index].0);
    }

    fn next_example(&mut self) {
        let next = (self.example_index + 1) % EXAMPLES.len();
        self.load_example(next);
    }

    fn previous_example(&mut self) {
        let next = (self.example_index + EXAMPLES.len() - 1) % EXAMPLES.len();
        self.load_example(next);
    }

    fn address(&self) -> String {
        if self.mode == Mode::Edit {
            "panjara://kartuli/scratch".to_string()
        } else {
            format!("panjara://kartuli/example/{}", self.example_index + 1)
        }
    }

    pub fn globals(&self, width: usize, height: usize) -> HashMap<String, Value> {
        let mut g: HashMap<String, Value> = HashMap::new();
        let mut put_int = |name: &str, n: i64| {
            g.insert(name.to_string(), Value::Int(n));
        };
        put_int("w", width as i64);
        put_int("h", height as i64);
        put_int("example_index", (self.example_index + 1) as i64);
        put_int("example_count", EXAMPLES.len() as i64);
        put_int("bg_top", C_BG_TOP as i64);
        put_int("bg_bottom", C_BG_BOTTOM as i64);
        put_int("panel", C_PANEL as i64);
        put_int("panel_alt", C_PANEL_ALT as i64);
        put_int("border", C_BORDER as i64);
        put_int("fg", C_FG as i64);
        put_int("dim", C_DIM as i64);
        put_int("accent", C_ACCENT as i64);
        put_int("accent2", C_ACCENT2 as i64);
        put_int("accent3", C_ACCENT3 as i64);
        put_int("ok", C_OK as i64);
        put_int("err", C_ERR as i64);
        put_int("codebg", C_CODEBG as i64);
        put_int("field", C_FIELD as i64);
        put_int("on_accent", C_ON_ACCENT as i64);
        put_int("selbg", C_SELBG as i64);
        put_int("selfg", C_SELFG as i64);
        g.insert(
            "examples".to_string(),
            Value::list(
                EXAMPLES
                    .iter()
                    .map(|(name, _)| Value::Str((*name).to_string()))
                    .collect(),
            ),
        );
        g.insert("address".to_string(), Value::Str(self.address()));
        g.insert("source".to_string(), Value::Str(self.source.clone()));
        g.insert("output".to_string(), Value::Str(self.output.clone()));
        g.insert("errmsg".to_string(), Value::Str(self.errmsg.clone()));
        g.insert("status".to_string(), Value::Str(self.status.clone()));
        g.insert("command".to_string(), Value::Str(self.command.clone()));
        g.insert(
            "mode".to_string(),
            Value::Str(self.mode.as_str().to_string()),
        );
        g.insert("edit".to_string(), Value::Str(self.edit.clone()));
        g.insert("page_name".to_string(), Value::Str(PAGE_NAME.to_string()));
        g
    }

    /// Evaluate the page into a fresh pixel canvas.  Panjara controls every
    /// pixel; Rust only passes the runtime state above.
    pub fn draw(&self, page: &Page, width: usize, height: usize) -> Result<Canvas, String> {
        let mut canvas = Canvas::new(width.max(1), height.max(1));
        let mut print_out = String::new();
        let globals = self.globals(width.max(1), height.max(1));
        match run_program(&page.program, &mut canvas, globals, &mut print_out) {
            Ok(_) => Ok(canvas),
            Err(e) => Err(format!(
                "Panjara error [line {}]: {}",
                e.line, e.message
            )),
        }
    }

    fn paint(&self, page: &Page, fb: &mut FrameBuffer) {
        match self.draw(page, fb.width(), fb.height()) {
            Ok(canvas) => {
                if !canvas.replace_window_buffer(fb) {
                    error_frame(fb, "Panjara frame dimensions do not match the window buffer");
                }
            }
            Err(e) => error_frame(fb, &e),
        }
    }

    pub fn handle_key(&mut self, key: Key) -> bool {
        if let Key::Char(c) = key {
            if c == '\u{11}' || c == '\u{3}' {
                return true;
            }
        }
        match self.mode {
            Mode::Help => {
                if matches!(key, Key::Esc | Key::Enter | Key::Tab) {
                    self.mode = Mode::Normal;
                    self.status = "დახმარება დაიხურა".to_string();
                }
                false
            }
            Mode::Edit => self.handle_edit_key(key),
            Mode::Normal => self.handle_normal_key(key),
        }
    }

    fn handle_normal_key(&mut self, key: Key) -> bool {
        match key {
            Key::Char(c) => {
                if !c.is_control() {
                    self.command.push(c);
                }
                false
            }
            Key::Enter => self.dispatch_command(),
            Key::Tab | Key::Down | Key::Right => {
                self.next_example();
                false
            }
            Key::Up | Key::Left => {
                self.previous_example();
                false
            }
            Key::Backspace => {
                self.command.pop();
                false
            }
            Key::Esc => {
                if !self.command.is_empty() {
                    self.command.clear();
                    self.status = "ბრძანება გასუფთავდა".to_string();
                }
                false
            }
        }
    }

    fn handle_edit_key(&mut self, key: Key) -> bool {
        match key {
            Key::Char(c) => {
                if !c.is_control() {
                    self.command.push(c);
                }
                false
            }
            Key::Enter => {
                let typed = self.command.trim().to_string();
                if typed == CMD_END_EDIT {
                    self.source = self.edit.clone();
                    self.mode = Mode::Normal;
                    self.edit.clear();
                    self.command.clear();
                    self.output.clear();
                    self.errmsg.clear();
                    self.status = "წყარო შენახულია · გაშვება მზადაა".to_string();
                } else {
                    self.edit.push_str(&self.command);
                    self.edit.push('\n');
                    self.command.clear();
                }
                false
            }
            Key::Tab => {
                self.command.push_str("    ");
                false
            }
            Key::Backspace => {
                if self.command.is_empty() {
                    self.edit.pop();
                } else {
                    self.command.pop();
                }
                false
            }
            Key::Esc => {
                self.mode = Mode::Normal;
                self.edit.clear();
                self.command.clear();
                self.status = "რედაქტირება გაუქმდა".to_string();
                false
            }
            _ => false,
        }
    }

    fn dispatch_command(&mut self) -> bool {
        let raw = self.command.trim().to_string();
        self.command.clear();
        if raw.is_empty() {
            return false;
        }
        let parts: Vec<&str> = raw.split_whitespace().collect();
        let head = parts.first().copied().unwrap_or("");
        match head {
            CMD_RUN => {
                self.run_current();
                false
            }
            CMD_EXAMPLE => {
                if parts.len() > 1 {
                    match parts[1].parse::<usize>() {
                        Ok(n) if n >= 1 && n <= EXAMPLES.len() => self.load_example(n - 1),
                        _ => {
                            self.status = format!("მაგალითი: {} არ არსებობს", parts[1]);
                        }
                    }
                } else {
                    self.next_example();
                }
                false
            }
            CMD_CLEAR => {
                self.output.clear();
                self.errmsg.clear();
                self.status = "გამოსავალი გასუფთავდა".to_string();
                false
            }
            CMD_HELP => {
                self.mode = Mode::Help;
                self.status = "დახმარება · Esc / Enter / Tab ხურავს".to_string();
                false
            }
            CMD_EDIT => {
                self.mode = Mode::Edit;
                self.edit = self.source.clone();
                if !self.edit.ends_with('\n') {
                    self.edit.push('\n');
                }
                self.errmsg.clear();
                self.status =
                    "რედაქტირება · Enter = ხაზის დამატება · დასასრული + Enter = შენახვა · Esc = გაუქმება"
                        .to_string();
                false
            }
            CMD_QUIT => true,
            other => {
                self.status = format!("უცნობი ბრძანება: {}", other);
                false
            }
        }
    }

    fn run_current(&mut self) {
        let outcome = run_kartuli(&self.source);
        self.output = outcome.stdout.trim_end_matches('\n').to_string();
        self.errmsg = outcome.stderr.trim_end_matches('\n').to_string();
        if outcome.ok && self.errmsg.is_empty() {
            self.status = "შესრულდა · გამოსავალი განახლდა".to_string();
        } else {
            self.status = "შეცდომა · იხილე გამოსავალი".to_string();
        }
    }
}

struct KartuliOutcome {
    ok: bool,
    stdout: String,
    stderr: String,
}

fn kartuli_binary() -> PathBuf {
    if let Some(path) = env::var_os("KARTULI") {
        let candidate = PathBuf::from(path);
        if candidate.exists() {
            return candidate;
        }
    }
    if let Ok(exe) = env::current_exe() {
        if let Some(dir) = exe.parent() {
            // Repository layout: 前端语言/浏览器/panjara beside
            // 后端语言/解释器/kartuli.  Keep the legacy sibling lookup too.
            let candidates = [
                dir.join("kartuli"),
                dir.join("../../后端语言/解释器/kartuli"),
            ];
            for candidate in candidates {
                if candidate.exists() {
                    return candidate;
                }
            }
        }
    }
    // Also work when launched from the repository root.
    let candidates = [
        PathBuf::from("./kartuli"),
        PathBuf::from("./后端语言/解释器/kartuli"),
    ];
    for candidate in candidates {
        if candidate.exists() {
            return candidate;
        }
    }
    PathBuf::from("kartuli")
}

fn run_kartuli(source: &str) -> KartuliOutcome {
    let binary = kartuli_binary();
    match Command::new(&binary)
        .arg("eval")
        .arg(source)
        .stdin(Stdio::null())
        .output()
    {
        Ok(out) => KartuliOutcome {
            ok: out.status.success(),
            stdout: String::from_utf8_lossy(&out.stdout).into_owned(),
            stderr: String::from_utf8_lossy(&out.stderr).into_owned(),
        },
        Err(e) => KartuliOutcome {
            ok: false,
            stdout: String::new(),
            stderr: format!(
                "ვერ გავუშვი Kartuli ინტერპრეტატორი ('{}'): {}",
                binary.display(),
                e
            ),
        },
    }
}

fn error_frame(fb: &mut FrameBuffer, message: &str) {
    fb.clear(Color::rgb(9, 19, 33));
    fb.text(
        36.0,
        34.0,
        "Panjara page error",
        18.0,
        Color::rgb(255, 124, 124),
        Font::DisplayBold,
    );
    fb.text(
        36.0,
        64.0,
        message,
        12.0,
        Color::rgb(238, 244, 252),
        Font::Mono,
    );
}

/// Tokens for the Kartuli source highlighter shown in the Panjara page.
///
/// The returned pair is `(text, kind)` where kind is:
/// 0 plain, 1 keyword, 2 comment, 3 string, 4 number, 5 builtin, 6 operator.
/// Concatenating all `text` values reconstructs the input line exactly.
pub fn kartuli_tokens(line: &str) -> Vec<(String, i64)> {
    const KEYWORDS: &[&str] = &[
        "თუ", "მაშინ", "სხვა", "სანამ", "გააკეთე", "თითოეული", "შიგნით", "ფუნქცია",
        "დააბრუნე", "ცვლადი", "მოდი", "ჭეშმარიტი", "მცდარი", "არაფერი", "და", "ან", "არა",
        "შეწყვიტე", "გააგრძელე", "დასასრული",
    ];
    const BUILTINS: &[&str] = &[
        "print", "write", "readfile", "writefile", "length", "type_of", "str", "num", "abs",
        "min", "max", "sqrt", "floor", "ceil", "range", "map", "filter", "reduce", "push",
        "pop", "join", "split", "upper", "lower", "trim", "substring", "contains", "index_of",
        "reverse", "sum", "avg", "prod", "concat", "sin", "cos", "exp", "log", "new", "load",
        "store", "free", "ბეჭდვა", "წაკითხვა", "სიგრძე", "დიაპაზონი", "ახალი", "ჩატვირთვა",
        "შენახვა", "გათავისუფლება",
    ];
    let chars: Vec<char> = line.chars().collect();
    let mut out: Vec<(String, i64)> = Vec::new();
    let mut i = 0usize;

    while i < chars.len() {
        let c = chars[i];
        if c == '/' && i + 1 < chars.len() && chars[i + 1] == '/' {
            out.push((chars[i..].iter().collect(), 2));
            break;
        }
        if c == '"' {
            let mut j = i + 1;
            let mut closed = false;
            while j < chars.len() {
                if chars[j] == '\\' && j + 1 < chars.len() {
                    j += 2;
                    continue;
                }
                if chars[j] == '"' {
                    j += 1;
                    closed = true;
                    break;
                }
                j += 1;
            }
            let end = if closed { j } else { chars.len() };
            out.push((chars[i..end].iter().collect(), 3));
            i = end;
            continue;
        }
        if c.is_ascii_digit() {
            let mut j = i;
            while j < chars.len()
                && (chars[j].is_ascii_digit() || chars[j] == '.' || chars[j] == '_')
            {
                j += 1;
            }
            out.push((chars[i..j].iter().collect(), 4));
            i = j;
            continue;
        }
        if c.is_alphabetic() || c == '_' {
            let mut j = i;
            while j < chars.len() && (chars[j].is_alphanumeric() || chars[j] == '_') {
                j += 1;
            }
            let word: String = chars[i..j].iter().collect();
            let kind = if KEYWORDS.contains(&word.as_str()) {
                1
            } else if BUILTINS.contains(&word.as_str()) {
                5
            } else {
                0
            };
            out.push((word, kind));
            i = j;
            continue;
        }
        if c == ' ' || c == '\t' {
            let mut j = i;
            while j < chars.len() && (chars[j] == ' ' || chars[j] == '\t') {
                j += 1;
            }
            out.push((chars[i..j].iter().collect(), 0));
            i = j;
            continue;
        }
        out.push((c.to_string(), 6));
        i += 1;
    }
    out
}

/// Decode a `--keys` string into native key events.  Supports the old browser
/// escapes: `\n \t \b \e \\ \uXXXX \u{...}`.  Literal newline / Tab / Backspace
/// / Esc characters are also accepted.
pub fn decode_keys(text: &str) -> Result<Vec<Key>, String> {
    fn key_for(c: char) -> Key {
        match c {
            '\n' | '\r' => Key::Enter,
            '\t' => Key::Tab,
            '\u{7f}' | '\u{8}' => Key::Backspace,
            '\u{1b}' => Key::Esc,
            other => Key::Char(other),
        }
    }
    let chars: Vec<char> = text.chars().collect();
    let mut out = Vec::new();
    let mut i = 0usize;
    while i < chars.len() {
        let c = chars[i];
        if c == '\\' {
            i += 1;
            if i >= chars.len() {
                return Err("--keys ends with a bare backslash".to_string());
            }
            let esc = chars[i];
            i += 1;
            match esc {
                'n' | 'r' => out.push(Key::Enter),
                't' => out.push(Key::Tab),
                'b' => out.push(Key::Backspace),
                'e' | 'E' => out.push(Key::Esc),
                '\\' => out.push(Key::Char('\\')),
                'u' => {
                    let mut hex = String::new();
                    if i < chars.len() && chars[i] == '{' {
                        i += 1;
                        while i < chars.len() && chars[i] != '}' {
                            hex.push(chars[i]);
                            i += 1;
                        }
                        if i >= chars.len() || chars[i] != '}' {
                            return Err("unfinished \\u{...} escape in --keys".to_string());
                        }
                        i += 1;
                    } else {
                        for _ in 0..4 {
                            if i >= chars.len() {
                                return Err("unfinished \\uXXXX escape in --keys".to_string());
                            }
                            hex.push(chars[i]);
                            i += 1;
                        }
                    }
                    let code = u32::from_str_radix(&hex, 16)
                        .map_err(|_| "invalid unicode escape in --keys".to_string())?;
                    let ch = char::from_u32(code)
                        .ok_or_else(|| "invalid unicode code point in --keys".to_string())?;
                    out.push(key_for(ch));
                }
                other => return Err(format!("unknown escape \\{} in --keys", other)),
            }
            continue;
        }
        i += 1;
        out.push(key_for(c));
    }
    Ok(out)
}

pub fn apply_keys(app: &mut App, keys: &[Key]) {
    for key in keys {
        if app.handle_key(*key) {
            break;
        }
    }
}

fn ui_title() -> String {
    "Kartuli — ქართული".to_string()
}

/// Open the native window.  The page program is evaluated for every repaint;
/// arrow/Tab keys, text characters, Enter, Backspace and Esc go to `App`.
pub fn launch(page: Page, width: usize, height: usize) -> i32 {
    let app = Rc::new(RefCell::new(App::new()));
    let page = Rc::new(page);
    let draw_app = app.clone();
    let draw_page = page.clone();
    let key_app = app;
    gfx::run_window(
        &ui_title(),
        width,
        height,
        move |fb| {
            let app = draw_app.borrow();
            app.paint(&draw_page, fb);
        },
        move |key| key_app.borrow_mut().handle_key(key),
    )
}
