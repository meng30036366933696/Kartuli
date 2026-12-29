//! Panjara evaluator, value model and pixel-paint builtins.
//!
//! Panjara is an imperative frontend language: pages compute positions with
//! variables, loops, lists and recursive functions, then call explicit
//! drawing builtins.  The self-drawn `canvas.rs` (backed by `gfx.rs`) is the
//! only surface it paints to.  No terminal cells, no browser DOM.

use crate::canvas::{self, Canvas};
use crate::gfx::Font;
use crate::parser::{BinOp, Expr, Stmt, StmtKind, UnOp};
use std::cell::RefCell;
use std::collections::HashMap;
use std::fmt;
use std::rc::Rc;

#[derive(Clone, Debug)]
pub enum Value {
    Nil,
    Bool(bool),
    Int(i64),
    Str(String),
    List(Rc<RefCell<Vec<Value>>>),
}

impl Value {
    pub fn list(items: Vec<Value>) -> Value {
        Value::List(Rc::new(RefCell::new(items)))
    }

    pub fn type_name(&self) -> &'static str {
        match self {
            Value::Nil => "nil",
            Value::Bool(_) => "bool",
            Value::Int(_) => "int",
            Value::Str(_) => "string",
            Value::List(_) => "list",
        }
    }

    pub fn truthy(&self) -> bool {
        match self {
            Value::Nil => false,
            Value::Bool(b) => *b,
            Value::Int(n) => *n != 0,
            Value::Str(s) => !s.is_empty(),
            Value::List(l) => !l.borrow().is_empty(),
        }
    }

    /// Display used by `print`/`str`: top-level strings are raw, list items are
    /// shown in a readable bracketed form.
    pub fn display(&self) -> String {
        match self {
            Value::Nil => "nil".to_string(),
            Value::Bool(b) => if *b { "true" } else { "false" }.to_string(),
            Value::Int(n) => n.to_string(),
            Value::Str(s) => s.clone(),
            Value::List(l) => {
                let parts: Vec<String> = l.borrow().iter().map(Value::repr).collect();
                format!("[{}]", parts.join(", "))
            }
        }
    }

    fn repr(&self) -> String {
        match self {
            Value::Str(s) => format!("{:?}", s),
            other => other.display(),
        }
    }
}

fn value_eq(a: &Value, b: &Value) -> bool {
    match (a, b) {
        (Value::Nil, Value::Nil) => true,
        (Value::Bool(x), Value::Bool(y)) => x == y,
        (Value::Int(x), Value::Int(y)) => x == y,
        (Value::Str(x), Value::Str(y)) => x == y,
        (Value::List(x), Value::List(y)) => {
            if Rc::ptr_eq(x, y) {
                return true;
            }
            let xb = x.borrow();
            let yb = y.borrow();
            if xb.len() != yb.len() {
                return false;
            }
            xb.iter().zip(yb.iter()).all(|(m, n)| value_eq(m, n))
        }
        _ => false,
    }
}

#[derive(Debug, Clone)]
pub struct RuntimeError {
    pub line: usize,
    pub message: String,
}

impl RuntimeError {
    pub fn new(line: usize, message: impl Into<String>) -> RuntimeError {
        RuntimeError {
            line,
            message: message.into(),
        }
    }
}

impl fmt::Display for RuntimeError {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        write!(f, "line {}: {}", self.line, self.message)
    }
}

#[derive(Clone)]
struct Binding {
    value: Value,
    mutable: bool,
}

#[derive(Clone)]
struct FuncDef {
    params: Vec<String>,
    body: Vec<Stmt>,
}

#[derive(Debug, Clone)]
enum Flow {
    Next,
    Return(Value),
    Break,
    Continue,
}

const ALIASES: &[(&str, &str)] = &[
    ("შეავსე", "fill"),
    ("დაწერე", "text"),
    ("ხაზი", "line"),
    ("წრე", "circle"),
    ("გაასუფთავე", "clear"),
    ("ფერი", "rgb"),
    ("სიგრძე", "len"),
    ("გაყავი", "split"),
    ("შეაერთე", "join"),
    ("მორთე", "trim"),
    ("ნაწილი", "substr"),
    ("შეიცავს", "contains"),
    ("იწყება", "starts_with"),
    ("მთავრდება", "ends_with"),
    ("შეცვალე", "replace"),
    ("გაიმეორე", "repeat"),
    ("დიდი", "upper"),
    ("პატარა", "lower"),
    ("ტექსტი", "str"),
    ("რიცხვი", "int"),
    ("ასოები", "chars"),
    ("შებრუნება", "reverse"),
    ("აბს", "abs"),
    ("მინ", "min"),
    ("მაქს", "max"),
    ("შეზღუდე", "clamp"),
    ("დიაპაზონი", "range"),
    ("დამატება", "push"),
    ("ამოღება", "pop"),
    ("ტოკენები", "tokens"),
    ("ბეჭდვა", "print"),
];

pub const BUILTINS: &[&str] = &[
    "clear",
    "fill",
    "stroke",
    "fill_rounded",
    "stroke_rounded",
    "shadow",
    "line",
    "circle",
    "circle_stroke",
    "arc",
    "gradient",
    "text",
    "text_clipped",
    "text_right",
    "text_clipped_right",
    "measure",
    "wrap",
    "rgb",
    "alpha",
    "len",
    "split",
    "join",
    "trim",
    "substr",
    "contains",
    "starts_with",
    "ends_with",
    "replace",
    "repeat",
    "upper",
    "lower",
    "str",
    "int",
    "chars",
    "reverse",
    "abs",
    "min",
    "max",
    "clamp",
    "range",
    "push",
    "pop",
    "tokens",
    "print",
];

pub fn canonical_builtin(name: &str) -> &str {
    for (local, canonical) in ALIASES {
        if name == *local {
            return canonical;
        }
    }
    name
}

pub fn is_builtin(name: &str) -> bool {
    let canonical = canonical_builtin(name);
    BUILTINS.contains(&canonical)
}

impl fmt::Display for Value {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        write!(f, "{}", self.display())
    }
}

pub struct Evaluator<'a> {
    globals: HashMap<String, Binding>,
    frames: Vec<HashMap<String, Binding>>,
    funcs: HashMap<String, FuncDef>,
    canvas: &'a mut Canvas,
    print_out: &'a mut String,
    steps: u64,
    step_limit: u64,
    call_depth: usize,
    cur_line: usize,
}

/// Run a parsed Panjara program once against a fresh pixel canvas.  A new
/// evaluator is created per frame, so language variables never leak between
/// repaints; the caller keeps the canvas.
pub fn run_program(
    program: &[Stmt],
    canvas: &mut Canvas,
    globals: HashMap<String, Value>,
    print_out: &mut String,
) -> Result<Value, RuntimeError> {
    let mut ev = Evaluator {
        globals: globals
            .into_iter()
            .map(|(k, v)| {
                (
                    k,
                    Binding {
                        value: v,
                        mutable: false,
                    },
                )
            })
            .collect(),
        frames: Vec::new(),
        funcs: HashMap::new(),
        canvas,
        print_out,
        steps: 0,
        step_limit: 5_000_000,
        call_depth: 0,
        cur_line: 1,
    };
    let flow = ev.exec_stmts(program)?;
    match flow {
        Flow::Next => Ok(Value::Nil),
        Flow::Return(value) => Ok(value),
        Flow::Break => ev.error("'შეწყვიტე' can only appear inside a loop"),
        Flow::Continue => ev.error("'გააგრძელე' can only appear inside a loop"),
    }
}

impl<'a> Evaluator<'a> {
    fn error<T>(&self, message: impl Into<String>) -> Result<T, RuntimeError> {
        Err(RuntimeError::new(self.cur_line, message))
    }

    fn tick(&mut self) -> Result<(), RuntimeError> {
        self.steps += 1;
        if self.steps > self.step_limit {
            return self.error("program step budget exceeded (possible infinite loop)");
        }
        Ok(())
    }

    fn declare(&mut self, name: String, value: Value, mutable: bool) {
        let binding = Binding { value, mutable };
        if let Some(frame) = self.frames.last_mut() {
            frame.insert(name, binding);
        } else {
            self.globals.insert(name, binding);
        }
    }

    fn get_var(&self, name: &str) -> Result<Value, RuntimeError> {
        for frame in self.frames.iter().rev() {
            if let Some(binding) = frame.get(name) {
                return Ok(binding.value.clone());
            }
        }
        if let Some(binding) = self.globals.get(name) {
            return Ok(binding.value.clone());
        }
        Err(RuntimeError::new(
            self.cur_line,
            format!("undefined variable '{}'", name),
        ))
    }

    fn assign_var(&mut self, name: &str, value: Value) -> Result<(), RuntimeError> {
        let exists_in_frame = self.frames.iter().any(|f| f.contains_key(name));
        let exists_in_global = self.globals.contains_key(name);
        if !exists_in_frame && !exists_in_global {
            return self.error(format!("undefined variable '{}'", name));
        }
        let mutable = if exists_in_frame {
            self.frames
                .iter()
                .rev()
                .find_map(|f| f.get(name).map(|b| b.mutable))
                .unwrap_or(false)
        } else {
            self.globals.get(name).map(|b| b.mutable).unwrap_or(false)
        };
        if !mutable {
            return self.error(format!(
                "cannot assign to immutable binding '{}' (declare it with 'ცვლადი')",
                name
            ));
        }
        if exists_in_frame {
            for frame in self.frames.iter_mut().rev() {
                if let Some(binding) = frame.get_mut(name) {
                    binding.value = value;
                    return Ok(());
                }
            }
        }
        if let Some(binding) = self.globals.get_mut(name) {
            binding.value = value;
            return Ok(());
        }
        self.error(format!("undefined variable '{}'", name))
    }

    fn exec_stmts(&mut self, stmts: &[Stmt]) -> Result<Flow, RuntimeError> {
        for stmt in stmts {
            self.cur_line = stmt.line;
            self.tick()?;
            match &stmt.kind {
                StmtKind::Let {
                    name,
                    value,
                    mutable,
                } => {
                    let value = self.eval_expr(value)?;
                    self.declare(name.clone(), value, *mutable);
                }
                StmtKind::Assign { name, value } => {
                    let value = self.eval_expr(value)?;
                    self.assign_var(name, value)?;
                }
                StmtKind::IndexAssign {
                    name,
                    index,
                    value,
                } => {
                    let index = self.eval_expr(index)?;
                    let value = self.eval_expr(value)?;
                    let target = self.get_var(name)?;
                    match target {
                        Value::List(list) => {
                            let raw = self.as_int(&index, "list index")?;
                            let len = list.borrow().len() as i64;
                            let idx = if raw < 0 { len + raw } else { raw };
                            if idx < 0 || idx >= len {
                                return self.error(format!(
                                    "list index {} is out of range (length {})",
                                    raw, len
                                ));
                            }
                            list.borrow_mut()[idx as usize] = value;
                        }
                        other => {
                            return self.error(format!(
                                "cannot assign an index on {}",
                                other.type_name()
                            ))
                        }
                    }
                }
                StmtKind::Expr(expr) => {
                    self.eval_expr(expr)?;
                }
                StmtKind::If {
                    cond,
                    then_body,
                    else_body,
                } => {
                    let checked = self.eval_expr(cond)?.truthy();
                    let branch = if checked { then_body } else { else_body };
                    self.frames.push(HashMap::new());
                    let result = self.exec_stmts(branch);
                    self.frames.pop();
                    let flow = result?;
                    if !matches!(&flow, Flow::Next) {
                        return Ok(flow);
                    }
                }
                StmtKind::While { cond, body } => {
                    self.frames.push(HashMap::new());
                    let result = self.exec_while(cond, body);
                    self.frames.pop();
                    let flow = result?;
                    if !matches!(&flow, Flow::Next) {
                        return Ok(flow);
                    }
                }
                StmtKind::For { name, iter, body } => {
                    let iterable = self.eval_expr(iter)?;
                    let items: Vec<Value> = match iterable {
                        Value::List(list) => list.borrow().clone(),
                        Value::Str(s) => s
                            .chars()
                            .map(|c| Value::Str(c.to_string()))
                            .collect(),
                        other => {
                            return self.error(format!(
                                "'თითოეული' expects a list or string, got {}",
                                other.type_name()
                            ))
                        }
                    };
                    self.frames.push(HashMap::new());
                    let mut early: Option<Flow> = None;
                    for item in items {
                        self.frames.last_mut().unwrap().insert(
                            name.clone(),
                            Binding {
                                value: item,
                                mutable: false,
                            },
                        );
                        self.cur_line = stmt.line;
                        match self.exec_stmts(body) {
                            Ok(Flow::Next) => {}
                            Ok(Flow::Break) => break,
                            Ok(Flow::Continue) => continue,
                            Ok(Flow::Return(value)) => {
                                early = Some(Flow::Return(value));
                                break;
                            }
                            Err(e) => {
                                self.frames.pop();
                                return Err(e);
                            }
                        }
                    }
                    self.frames.pop();
                    if let Some(flow) = early {
                        return Ok(flow);
                    }
                }
                StmtKind::FnDef { name, params, body } => {
                    self.funcs.insert(
                        name.clone(),
                        FuncDef {
                            params: params.clone(),
                            body: body.clone(),
                        },
                    );
                }
                StmtKind::Return(value) => {
                    let value = match value {
                        Some(expr) => self.eval_expr(expr)?,
                        None => Value::Nil,
                    };
                    return Ok(Flow::Return(value));
                }
                StmtKind::Break => return Ok(Flow::Break),
                StmtKind::Continue => return Ok(Flow::Continue),
            }
        }
        Ok(Flow::Next)
    }

    /// Returns the value only for a `return`; loop control is handled by the
    /// caller.  We use a tiny error-free protocol: `Ok(Some(value))` means a
    /// function-level return, `Ok(None)` means the loop finished normally.
    fn exec_while(
        &mut self,
        cond: &Expr,
        body: &[Stmt],
    ) -> Result<Flow, RuntimeError> {
        loop {
            let checked = self.eval_expr(cond)?.truthy();
            if !checked {
                return Ok(Flow::Next);
            }
            match self.exec_stmts(body)? {
                Flow::Next => {}
                Flow::Continue => continue,
                Flow::Break => return Ok(Flow::Next),
                Flow::Return(value) => return Ok(Flow::Return(value)),
            }
        }
    }

    fn eval_expr(&mut self, expr: &Expr) -> Result<Value, RuntimeError> {
        self.tick()?;
        match expr {
            Expr::Num(n) => Ok(Value::Int(*n)),
            Expr::Str(s) => Ok(Value::Str(s.clone())),
            Expr::Bool(b) => Ok(Value::Bool(*b)),
            Expr::Nil => Ok(Value::Nil),
            Expr::Var(name) => self.get_var(name),
            Expr::List(items) => {
                let mut values = Vec::with_capacity(items.len());
                for item in items {
                    values.push(self.eval_expr(item)?);
                }
                Ok(Value::list(values))
            }
            Expr::Unary { op, expr } => {
                let value = self.eval_expr(expr)?;
                match op {
                    UnOp::Neg => match value {
                        Value::Int(n) => match n.checked_neg() {
                            Some(n) => Ok(Value::Int(n)),
                            None => self.error("integer overflow in unary minus"),
                        },
                        other => self.error(format!(
                            "unary '-' expects an int, got {}",
                            other.type_name()
                        )),
                    },
                    UnOp::Not => Ok(Value::Bool(!value.truthy())),
                }
            }
            Expr::Binary { op, left, right } => {
                if *op == BinOp::And {
                    let l = self.eval_expr(left)?;
                    if !l.truthy() {
                        return Ok(Value::Bool(false));
                    }
                    let r = self.eval_expr(right)?;
                    return Ok(Value::Bool(r.truthy()));
                }
                if *op == BinOp::Or {
                    let l = self.eval_expr(left)?;
                    if l.truthy() {
                        return Ok(Value::Bool(true));
                    }
                    let r = self.eval_expr(right)?;
                    return Ok(Value::Bool(r.truthy()));
                }
                let l = self.eval_expr(left)?;
                let r = self.eval_expr(right)?;
                self.apply_binary(*op, l, r)
            }
            Expr::Call { name, args } => {
                let mut values = Vec::with_capacity(args.len());
                for arg in args {
                    values.push(self.eval_expr(arg)?);
                }
                self.call(name, &values)
            }
            Expr::Index { target, index } => {
                let target = self.eval_expr(target)?;
                let index = self.eval_expr(index)?;
                self.index_get(&target, &index)
            }
        }
    }

    fn apply_binary(&mut self, op: BinOp, left: Value, right: Value) -> Result<Value, RuntimeError> {
        match op {
            BinOp::Add => match (left, right) {
                (Value::Int(a), Value::Int(b)) => match a.checked_add(b) {
                    Some(v) => Ok(Value::Int(v)),
                    None => self.error("integer overflow in '+'"),
                },
                (Value::Str(a), Value::Str(b)) => Ok(Value::Str(a + &b)),
                (Value::List(a), Value::List(b)) => {
                    let mut items = a.borrow().clone();
                    items.extend(b.borrow().iter().cloned());
                    Ok(Value::list(items))
                }
                (a, b) => self.error(format!(
                    "'+' cannot combine {} and {}",
                    a.type_name(),
                    b.type_name()
                )),
            },
            BinOp::Sub | BinOp::Mul | BinOp::Div | BinOp::Mod => {
                let (a, b) = match (left, right) {
                    (Value::Int(a), Value::Int(b)) => (a, b),
                    (a, b) => {
                        return self.error(format!(
                            "arithmetic expects ints, got {} and {}",
                            a.type_name(),
                            b.type_name()
                        ))
                    }
                };
                match op {
                    BinOp::Sub => match a.checked_sub(b) {
                        Some(v) => Ok(Value::Int(v)),
                        None => self.error("integer overflow in '-'"),
                    },
                    BinOp::Mul => match a.checked_mul(b) {
                        Some(v) => Ok(Value::Int(v)),
                        None => self.error("integer overflow in '*'"),
                    },
                    BinOp::Div => {
                        if b == 0 {
                            self.error("division by zero")
                        } else {
                            match a.checked_div(b) {
                                Some(v) => Ok(Value::Int(v)),
                                None => self.error("integer overflow in '/'"),
                            }
                        }
                    }
                    BinOp::Mod => {
                        if b == 0 {
                            self.error("modulo by zero")
                        } else {
                            match a.checked_rem(b) {
                                Some(v) => Ok(Value::Int(v)),
                                None => self.error("integer overflow in '%'"),
                            }
                        }
                    }
                    _ => unreachable!(),
                }
            }
            BinOp::Eq => Ok(Value::Bool(value_eq(&left, &right))),
            BinOp::Ne => Ok(Value::Bool(!value_eq(&left, &right))),
            BinOp::Lt | BinOp::Le | BinOp::Gt | BinOp::Ge => {
                let ordering = match (&left, &right) {
                    (Value::Int(a), Value::Int(b)) => a.partial_cmp(b),
                    (Value::Str(a), Value::Str(b)) => a.partial_cmp(b),
                    (a, b) => {
                        return self.error(format!(
                            "comparison expects two ints or two strings, got {} and {}",
                            a.type_name(),
                            b.type_name()
                        ))
                    }
                };
                let result = match (op, ordering) {
                    (BinOp::Lt, Some(std::cmp::Ordering::Less)) => true,
                    (BinOp::Le, Some(std::cmp::Ordering::Less | std::cmp::Ordering::Equal)) => true,
                    (BinOp::Gt, Some(std::cmp::Ordering::Greater)) => true,
                    (BinOp::Ge, Some(std::cmp::Ordering::Greater | std::cmp::Ordering::Equal)) => true,
                    _ => false,
                };
                Ok(Value::Bool(result))
            }
            BinOp::And | BinOp::Or => unreachable!(),
        }
    }

    fn index_get(&mut self, target: &Value, index: &Value) -> Result<Value, RuntimeError> {
        match target {
            Value::List(list) => {
                let raw = self.as_int(index, "list index")?;
                let len = list.borrow().len() as i64;
                let idx = if raw < 0 { len + raw } else { raw };
                if idx < 0 || idx >= len {
                    return self.error(format!(
                        "list index {} is out of range (length {})",
                        raw, len
                    ));
                }
                Ok(list.borrow()[idx as usize].clone())
            }
            Value::Str(s) => {
                let raw = self.as_int(index, "string index")?;
                let chars: Vec<char> = s.chars().collect();
                let len = chars.len() as i64;
                let idx = if raw < 0 { len + raw } else { raw };
                if idx < 0 || idx >= len {
                    return self.error(format!(
                        "string index {} is out of range (length {})",
                        raw, len
                    ));
                }
                Ok(Value::Str(chars[idx as usize].to_string()))
            }
            other => self.error(format!(
                "cannot index a value of type {}",
                other.type_name()
            )),
        }
    }

    fn call(&mut self, name: &str, args: &[Value]) -> Result<Value, RuntimeError> {
        if let Some(def) = self.funcs.get(name).cloned() {
            return self.call_user(name, &def, args);
        }
        self.call_builtin(name, args)
    }

    fn call_user(&mut self, name: &str, def: &FuncDef, args: &[Value]) -> Result<Value, RuntimeError> {
        if args.len() != def.params.len() {
            return self.error(format!(
                "function '{}' expects {} argument(s), got {}",
                name,
                def.params.len(),
                args.len()
            ));
        }
        if self.call_depth >= 128 {
            return self.error("function call depth limit (128) exceeded");
        }
        let mut frame = HashMap::new();
        for (param, value) in def.params.iter().zip(args.iter()) {
            frame.insert(
                param.clone(),
                Binding {
                    value: value.clone(),
                    mutable: false,
                },
            );
        }
        let saved = std::mem::replace(&mut self.frames, vec![frame]);
        self.call_depth += 1;
        let result = self.exec_stmts(&def.body);
        self.call_depth -= 1;
        self.frames = saved;
        match result? {
            Flow::Return(value) => Ok(value),
            Flow::Next => Ok(Value::Nil),
            Flow::Break => self.error("'შეწყვიტე' escapes a function without a loop"),
            Flow::Continue => self.error("'გააგრძელე' escapes a function without a loop"),
        }
    }

    fn as_int(&self, value: &Value, what: &str) -> Result<i64, RuntimeError> {
        match value {
            Value::Int(n) => Ok(*n),
            other => Err(RuntimeError::new(
                self.cur_line,
                format!("{} expects an int, got {}", what, other.type_name()),
            )),
        }
    }

    fn as_str<'b>(&self, value: &'b Value, what: &str) -> Result<&'b str, RuntimeError> {
        match value {
            Value::Str(s) => Ok(s),
            other => Err(RuntimeError::new(
                self.cur_line,
                format!("{} expects a string, got {}", what, other.type_name()),
            )),
        }
    }

    fn as_color(&self, value: &Value, what: &str) -> Result<u32, RuntimeError> {
        let n = self.as_int(value, what)?;
        if !(0..=u32::MAX as i64).contains(&n) {
            return Err(RuntimeError::new(
                self.cur_line,
                format!(
                    "{} must be a 0xAARRGGBB colour integer, got {}",
                    what, n
                ),
            ));
        }
        Ok(n as u32)
    }

    fn as_font(&self, value: &Value, what: &str) -> Result<Font, RuntimeError> {
        let name = self.as_str(value, what)?.to_string();
        match canvas::font_by_name(&name) {
            Ok(font) => Ok(font),
            Err(e) => Err(RuntimeError::new(self.cur_line, e)),
        }
    }

    fn check_arity(&self, name: &str, args: &[Value], n: usize) -> Result<(), RuntimeError> {
        if args.len() != n {
            Err(RuntimeError::new(
                self.cur_line,
                format!(
                    "{} expects {} argument(s), got {}",
                    name,
                    n,
                    args.len()
                ),
            ))
        } else {
            Ok(())
        }
    }

    fn call_builtin(&mut self, raw_name: &str, args: &[Value]) -> Result<Value, RuntimeError> {
        let name = canonical_builtin(raw_name);
        match name {
            "clear" => {
                self.check_arity(name, args, 1)?;
                let color = self.as_color(&args[0], "clear colour")?;
                self.canvas.clear(color);
                Ok(Value::Nil)
            }
            "fill" => {
                self.check_arity(name, args, 5)?;
                let x = self.as_int(&args[0], "fill x")?;
                let y = self.as_int(&args[1], "fill y")?;
                let w = self.as_int(&args[2], "fill width")?;
                let h = self.as_int(&args[3], "fill height")?;
                let color = self.as_color(&args[4], "fill colour")?;
                self.canvas.fill(x, y, w, h, color);
                Ok(Value::Nil)
            }
            "stroke" => {
                self.check_arity(name, args, 6)?;
                let x = self.as_int(&args[0], "stroke x")?;
                let y = self.as_int(&args[1], "stroke y")?;
                let w = self.as_int(&args[2], "stroke width")?;
                let h = self.as_int(&args[3], "stroke height")?;
                let color = self.as_color(&args[4], "stroke colour")?;
                let width = self.as_int(&args[5], "stroke line width")?;
                self.canvas.stroke(x, y, w, h, color, width);
                Ok(Value::Nil)
            }
            "fill_rounded" => {
                self.check_arity(name, args, 6)?;
                let x = self.as_int(&args[0], "fill_rounded x")?;
                let y = self.as_int(&args[1], "fill_rounded y")?;
                let w = self.as_int(&args[2], "fill_rounded width")?;
                let h = self.as_int(&args[3], "fill_rounded height")?;
                let radius = self.as_int(&args[4], "fill_rounded radius")?;
                let color = self.as_color(&args[5], "fill_rounded colour")?;
                self.canvas.fill_rounded(x, y, w, h, radius, color);
                Ok(Value::Nil)
            }
            "stroke_rounded" => {
                self.check_arity(name, args, 7)?;
                let x = self.as_int(&args[0], "stroke_rounded x")?;
                let y = self.as_int(&args[1], "stroke_rounded y")?;
                let w = self.as_int(&args[2], "stroke_rounded width")?;
                let h = self.as_int(&args[3], "stroke_rounded height")?;
                let radius = self.as_int(&args[4], "stroke_rounded radius")?;
                let color = self.as_color(&args[5], "stroke_rounded colour")?;
                let width = self.as_int(&args[6], "stroke_rounded line width")?;
                self.canvas
                    .stroke_rounded(x, y, w, h, radius, color, width);
                Ok(Value::Nil)
            }
            "shadow" => {
                self.check_arity(name, args, 7)?;
                let x = self.as_int(&args[0], "shadow x")?;
                let y = self.as_int(&args[1], "shadow y")?;
                let w = self.as_int(&args[2], "shadow width")?;
                let h = self.as_int(&args[3], "shadow height")?;
                let radius = self.as_int(&args[4], "shadow radius")?;
                let spread = self.as_int(&args[5], "shadow spread")?;
                let alpha = self.as_int(&args[6], "shadow alpha")?;
                self.canvas
                    .shadow(x, y, w, h, radius, spread, alpha);
                Ok(Value::Nil)
            }
            "line" => {
                self.check_arity(name, args, 6)?;
                let x1 = self.as_int(&args[0], "line x1")?;
                let y1 = self.as_int(&args[1], "line y1")?;
                let x2 = self.as_int(&args[2], "line x2")?;
                let y2 = self.as_int(&args[3], "line y2")?;
                let color = self.as_color(&args[4], "line colour")?;
                let width = self.as_int(&args[5], "line width")?;
                self.canvas.line(x1, y1, x2, y2, color, width);
                Ok(Value::Nil)
            }
            "circle" => {
                self.check_arity(name, args, 4)?;
                let cx = self.as_int(&args[0], "circle cx")?;
                let cy = self.as_int(&args[1], "circle cy")?;
                let r = self.as_int(&args[2], "circle radius")?;
                let color = self.as_color(&args[3], "circle colour")?;
                self.canvas.circle(cx, cy, r, color);
                Ok(Value::Nil)
            }
            "circle_stroke" => {
                self.check_arity(name, args, 5)?;
                let cx = self.as_int(&args[0], "circle_stroke cx")?;
                let cy = self.as_int(&args[1], "circle_stroke cy")?;
                let r = self.as_int(&args[2], "circle_stroke radius")?;
                let color = self.as_color(&args[3], "circle_stroke colour")?;
                let width = self.as_int(&args[4], "circle_stroke line width")?;
                self.canvas.circle_stroke(cx, cy, r, color, width);
                Ok(Value::Nil)
            }
            "arc" => {
                self.check_arity(name, args, 7)?;
                let cx = self.as_int(&args[0], "arc cx")?;
                let cy = self.as_int(&args[1], "arc cy")?;
                let inner = self.as_int(&args[2], "arc inner radius")?;
                let outer = self.as_int(&args[3], "arc outer radius")?;
                let start = self.as_int(&args[4], "arc start degrees")?;
                let sweep = self.as_int(&args[5], "arc sweep degrees")?;
                let color = self.as_color(&args[6], "arc colour")?;
                self.canvas.arc(cx, cy, inner, outer, start, sweep, color);
                Ok(Value::Nil)
            }
            "gradient" => {
                self.check_arity(name, args, 7)?;
                let x = self.as_int(&args[0], "gradient x")?;
                let y = self.as_int(&args[1], "gradient y")?;
                let w = self.as_int(&args[2], "gradient width")?;
                let h = self.as_int(&args[3], "gradient height")?;
                let c1 = self.as_color(&args[4], "gradient first colour")?;
                let c2 = self.as_color(&args[5], "gradient second colour")?;
                let vertical = args[6].truthy();
                self.canvas.gradient(x, y, w, h, c1, c2, vertical);
                Ok(Value::Nil)
            }
            "text" => {
                self.check_arity(name, args, 6)?;
                let x = self.as_int(&args[0], "text x")?;
                let y = self.as_int(&args[1], "text y")?;
                let s = self.as_str(&args[2], "text")?.to_string();
                let size = self.as_int(&args[3], "text size")?;
                let color = self.as_color(&args[4], "text colour")?;
                let font = self.as_font(&args[5], "text font")?;
                let w = self.canvas.text(x, y, &s, size, color, font);
                Ok(Value::Int(w))
            }
            "text_clipped" => {
                self.check_arity(name, args, 7)?;
                let x = self.as_int(&args[0], "text_clipped x")?;
                let y = self.as_int(&args[1], "text_clipped y")?;
                let s = self.as_str(&args[2], "text_clipped")?.to_string();
                let size = self.as_int(&args[3], "text_clipped size")?;
                let color = self.as_color(&args[4], "text_clipped colour")?;
                let font = self.as_font(&args[5], "text_clipped font")?;
                let maxw = self.as_int(&args[6], "text_clipped max width")?;
                let w = self
                    .canvas
                    .text_clipped(x, y, &s, size, color, font, maxw);
                Ok(Value::Int(w))
            }
            "text_right" => {
                self.check_arity(name, args, 6)?;
                let right_x = self.as_int(&args[0], "text_right x")?;
                let y = self.as_int(&args[1], "text_right y")?;
                let s = self.as_str(&args[2], "text_right")?.to_string();
                let size = self.as_int(&args[3], "text_right size")?;
                let color = self.as_color(&args[4], "text_right colour")?;
                let font = self.as_font(&args[5], "text_right font")?;
                let w = self.canvas.text_right(right_x, y, &s, size, color, font);
                Ok(Value::Int(w))
            }
            "text_clipped_right" => {
                self.check_arity(name, args, 7)?;
                let right_x = self.as_int(&args[0], "text_clipped_right x")?;
                let y = self.as_int(&args[1], "text_clipped_right y")?;
                let s = self.as_str(&args[2], "text_clipped_right")?.to_string();
                let size = self.as_int(&args[3], "text_clipped_right size")?;
                let color = self.as_color(&args[4], "text_clipped_right colour")?;
                let font = self.as_font(&args[5], "text_clipped_right font")?;
                let maxw = self.as_int(&args[6], "text_clipped_right max width")?;
                let w = self
                    .canvas
                    .text_clipped_right(right_x, y, &s, size, color, font, maxw);
                Ok(Value::Int(w))
            }
            "measure" => {
                self.check_arity(name, args, 3)?;
                let s = self.as_str(&args[0], "measure text")?.to_string();
                let size = self.as_int(&args[1], "measure size")?;
                let font = self.as_font(&args[2], "measure font")?;
                Ok(Value::Int(self.canvas.measure(&s, size, font)))
            }
            "wrap" => {
                self.check_arity(name, args, 4)?;
                let s = self.as_str(&args[0], "wrap text")?.to_string();
                let size = self.as_int(&args[1], "wrap size")?;
                let font = self.as_font(&args[2], "wrap font")?;
                let maxw = self.as_int(&args[3], "wrap max width")?;
                let lines = self.canvas.wrap(&s, size, font, maxw);
                Ok(Value::list(lines.into_iter().map(Value::Str).collect()))
            }
            "rgb" => {
                self.check_arity(name, args, 3)?;
                let r = self.as_int(&args[0], "rgb r")?;
                let g = self.as_int(&args[1], "rgb g")?;
                let b = self.as_int(&args[2], "rgb b")?;
                match canvas::rgb(r, g, b) {
                    Ok(color) => Ok(Value::Int(color as i64)),
                    Err(e) => self.error(e),
                }
            }
            "alpha" => {
                self.check_arity(name, args, 2)?;
                let color = self.as_color(&args[0], "alpha colour")?;
                let a = self.as_int(&args[1], "alpha value")?;
                match canvas::with_alpha(color, a) {
                    Ok(color) => Ok(Value::Int(color as i64)),
                    Err(e) => self.error(e),
                }
            }
            "print" => {
                let mut first = true;
                for arg in args {
                    if !first {
                        self.print_out.push(' ');
                    }
                    first = false;
                    self.print_out.push_str(&arg.display());
                }
                self.print_out.push('\n');
                Ok(Value::Nil)
            }
            "len" => {
                self.check_arity(name, args, 1)?;
                let n = match &args[0] {
                    Value::Str(s) => s.chars().count() as i64,
                    Value::List(list) => list.borrow().len() as i64,
                    other => {
                        return self.error(format!(
                            "len expects a string or list, got {}",
                            other.type_name()
                        ))
                    }
                };
                Ok(Value::Int(n))
            }
            "split" => {
                self.check_arity(name, args, 2)?;
                let s = self.as_str(&args[0], "split text")?.to_string();
                let sep = self.as_str(&args[1], "split separator")?.to_string();
                if sep.is_empty() {
                    return self.error("split separator must not be empty");
                }
                Ok(Value::list(
                    s.split(&sep)
                        .map(|part| Value::Str(part.to_string()))
                        .collect(),
                ))
            }
            "join" => {
                self.check_arity(name, args, 2)?;
                let sep = self.as_str(&args[1], "join separator")?.to_string();
                let list = match &args[0] {
                    Value::List(list) => list,
                    other => {
                        return self.error(format!(
                            "join expects a list, got {}",
                            other.type_name()
                        ))
                    }
                };
                let parts: Vec<String> = list.borrow().iter().map(Value::display).collect();
                Ok(Value::Str(parts.join(&sep)))
            }
            "trim" => {
                self.check_arity(name, args, 1)?;
                Ok(Value::Str(
                    self.as_str(&args[0], "trim")?.trim().to_string(),
                ))
            }
            "substr" => {
                self.check_arity(name, args, 3)?;
                let s = self.as_str(&args[0], "substr")?.to_string();
                let start = self.as_int(&args[1], "substr start")?;
                let count = self.as_int(&args[2], "substr length")?;
                if start < 0 || count < 0 {
                    return self.error("substr start and length must be non-negative");
                }
                let out: String = s
                    .chars()
                    .skip(start as usize)
                    .take(count as usize)
                    .collect();
                Ok(Value::Str(out))
            }
            "contains" | "starts_with" | "ends_with" => {
                self.check_arity(name, args, 2)?;
                let s = self.as_str(&args[0], name)?;
                let needle = self.as_str(&args[1], name)?;
                let result = match name {
                    "contains" => s.contains(needle),
                    "starts_with" => s.starts_with(needle),
                    _ => s.ends_with(needle),
                };
                Ok(Value::Bool(result))
            }
            "replace" => {
                self.check_arity(name, args, 3)?;
                let s = self.as_str(&args[0], "replace")?.to_string();
                let from = self.as_str(&args[1], "replace from")?.to_string();
                let to = self.as_str(&args[2], "replace to")?.to_string();
                Ok(Value::Str(s.replace(&from, &to)))
            }
            "repeat" => {
                self.check_arity(name, args, 2)?;
                let s = self.as_str(&args[0], "repeat")?.to_string();
                let n = self.as_int(&args[1], "repeat count")?;
                if n < 0 {
                    return self.error("repeat count must be non-negative");
                }
                let size = s.chars().count().saturating_mul(n as usize);
                if n > 1_000_000 || size > 2_000_000 {
                    return self.error("repeat result is too large");
                }
                Ok(Value::Str(s.repeat(n as usize)))
            }
            "upper" => {
                self.check_arity(name, args, 1)?;
                Ok(Value::Str(
                    self.as_str(&args[0], "upper")?.to_uppercase(),
                ))
            }
            "lower" => {
                self.check_arity(name, args, 1)?;
                Ok(Value::Str(
                    self.as_str(&args[0], "lower")?.to_lowercase(),
                ))
            }
            "str" => {
                self.check_arity(name, args, 1)?;
                Ok(Value::Str(args[0].display()))
            }
            "int" => {
                self.check_arity(name, args, 1)?;
                let n = match &args[0] {
                    Value::Int(n) => *n,
                    Value::Str(s) => match s.trim().parse::<i64>() {
                        Ok(n) => n,
                        Err(_) => {
                            return self.error(format!(
                                "cannot convert '{}' to an int",
                                s.chars().take(30).collect::<String>()
                            ))
                        }
                    },
                    other => {
                        return self.error(format!(
                            "int expects an int or string, got {}",
                            other.type_name()
                        ))
                    }
                };
                Ok(Value::Int(n))
            }
            "chars" => {
                self.check_arity(name, args, 1)?;
                let s = self.as_str(&args[0], "chars")?;
                Ok(Value::list(
                    s.chars().map(|c| Value::Str(c.to_string())).collect(),
                ))
            }
            "reverse" => {
                self.check_arity(name, args, 1)?;
                match &args[0] {
                    Value::Str(s) => Ok(Value::Str(s.chars().rev().collect())),
                    Value::List(list) => {
                        let items: Vec<Value> = list.borrow().iter().rev().cloned().collect();
                        Ok(Value::list(items))
                    }
                    other => self.error(format!(
                        "reverse expects a string or list, got {}",
                        other.type_name()
                    )),
                }
            }
            "abs" => {
                self.check_arity(name, args, 1)?;
                let n = self.as_int(&args[0], "abs")?;
                match n.checked_abs() {
                    Some(n) => Ok(Value::Int(n)),
                    None => self.error("integer overflow in abs"),
                }
            }
            "min" | "max" => {
                self.check_arity(name, args, 2)?;
                let a = self.as_int(&args[0], name)?;
                let b = self.as_int(&args[1], name)?;
                Ok(Value::Int(if name == "min" { a.min(b) } else { a.max(b) }))
            }
            "clamp" => {
                self.check_arity(name, args, 3)?;
                let x = self.as_int(&args[0], "clamp value")?;
                let lo = self.as_int(&args[1], "clamp low")?;
                let hi = self.as_int(&args[2], "clamp high")?;
                if lo > hi {
                    return self.error("clamp low must not be greater than clamp high");
                }
                Ok(Value::Int(x.clamp(lo, hi)))
            }
            "range" => {
                let (start, end) = match args.len() {
                    1 => (0, self.as_int(&args[0], "range end")?),
                    2 => (
                        self.as_int(&args[0], "range start")?,
                        self.as_int(&args[1], "range end")?,
                    ),
                    _ => {
                        return self.error(format!(
                            "range expects 1 or 2 arguments, got {}",
                            args.len()
                        ))
                    }
                };
                let span = end.saturating_sub(start);
                if span > 1_000_000 {
                    return self.error("range result is too large");
                }
                Ok(Value::list(if span <= 0 {
                    Vec::new()
                } else {
                    (start..end).map(Value::Int).collect()
                }))
            }
            "push" => {
                self.check_arity(name, args, 2)?;
                let list = match &args[0] {
                    Value::List(list) => list.clone(),
                    other => {
                        return self.error(format!(
                            "push expects a list, got {}",
                            other.type_name()
                        ))
                    }
                };
                list.borrow_mut().push(args[1].clone());
                Ok(Value::List(list))
            }
            "pop" => {
                self.check_arity(name, args, 1)?;
                let list = match &args[0] {
                    Value::List(list) => list.clone(),
                    other => {
                        return self.error(format!(
                            "pop expects a list, got {}",
                            other.type_name()
                        ))
                    }
                };
                let value = list.borrow_mut().pop().unwrap_or(Value::Nil);
                Ok(value)
            }
            "tokens" => {
                self.check_arity(name, args, 1)?;
                let line = self.as_str(&args[0], "tokens")?.to_string();
                let pairs = crate::browser::kartuli_tokens(&line);
                let items = pairs
                    .into_iter()
                    .map(|(text, kind)| {
                        Value::list(vec![Value::Str(text), Value::Int(kind)])
                    })
                    .collect();
                Ok(Value::list(items))
            }
            other => self.error(format!("unknown function '{}'", other)),
        }
    }
}
