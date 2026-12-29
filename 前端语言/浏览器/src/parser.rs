//! Panjara — the independent self-drawn graphical frontend language of Kartuli.
//!
//! This file contains the whole textual front end: a small Unicode lexer and a
//! recursive-descent parser that produces the AST consumed by `eval.rs`.
//! Panjara deliberately uses a brace syntax and `#` comments, not Kartuli's
//! end-word grammar.  The two languages only share the Georgian script.

use std::fmt;

#[derive(Debug, Clone, PartialEq)]
pub enum Token {
    Word(String),
    Num(i64),
    Str(String),
    Plus,
    Minus,
    Star,
    Slash,
    Percent,
    EqEq,
    NotEq,
    Lt,
    Le,
    Gt,
    Ge,
    Eq,
    Bang,
    LParen,
    RParen,
    LBrace,
    RBrace,
    LBracket,
    RBracket,
    Comma,
    Newline,
    Eof,
}

impl fmt::Display for Token {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        match self {
            Token::Word(w) => write!(f, "word '{}'", w),
            Token::Num(n) => write!(f, "number {}", n),
            Token::Str(_) => write!(f, "string"),
            Token::Plus => write!(f, "'+'"),
            Token::Minus => write!(f, "'-'"),
            Token::Star => write!(f, "'*'"),
            Token::Slash => write!(f, "'/'"),
            Token::Percent => write!(f, "'%'"),
            Token::EqEq => write!(f, "'=='"),
            Token::NotEq => write!(f, "'!='"),
            Token::Lt => write!(f, "'<'"),
            Token::Le => write!(f, "'<='"),
            Token::Gt => write!(f, "'>'"),
            Token::Ge => write!(f, "'>='"),
            Token::Eq => write!(f, "'='"),
            Token::Bang => write!(f, "'!'"),
            Token::LParen => write!(f, "'('"),
            Token::RParen => write!(f, "')'"),
            Token::LBrace => write!(f, "'{{'"),
            Token::RBrace => write!(f, "'}}'"),
            Token::LBracket => write!(f, "'['"),
            Token::RBracket => write!(f, "']'"),
            Token::Comma => write!(f, "','"),
            Token::Newline => write!(f, "newline"),
            Token::Eof => write!(f, "end of file"),
        }
    }
}

#[derive(Debug, Clone)]
pub struct SpannedToken {
    pub token: Token,
    pub line: usize,
}

#[derive(Debug, Clone)]
pub struct ParseError {
    pub line: usize,
    pub message: String,
}

impl ParseError {
    pub fn new(line: usize, message: impl Into<String>) -> ParseError {
        ParseError {
            line,
            message: message.into(),
        }
    }
}

impl fmt::Display for ParseError {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        write!(f, "line {}: {}", self.line, self.message)
    }
}

#[derive(Debug, Clone, Copy, PartialEq)]
pub enum UnOp {
    Neg,
    Not,
}

#[derive(Debug, Clone, Copy, PartialEq)]
pub enum BinOp {
    Add,
    Sub,
    Mul,
    Div,
    Mod,
    Eq,
    Ne,
    Lt,
    Le,
    Gt,
    Ge,
    And,
    Or,
}

#[derive(Debug, Clone)]
pub enum Expr {
    Num(i64),
    Str(String),
    Bool(bool),
    Nil,
    Var(String),
    List(Vec<Expr>),
    Unary {
        op: UnOp,
        expr: Box<Expr>,
    },
    Binary {
        op: BinOp,
        left: Box<Expr>,
        right: Box<Expr>,
    },
    Call {
        name: String,
        args: Vec<Expr>,
    },
    Index {
        target: Box<Expr>,
        index: Box<Expr>,
    },
}

#[derive(Debug, Clone)]
pub struct Stmt {
    pub line: usize,
    pub kind: StmtKind,
}

#[derive(Debug, Clone)]
pub enum StmtKind {
    Let {
        name: String,
        value: Expr,
        mutable: bool,
    },
    Assign {
        name: String,
        value: Expr,
    },
    IndexAssign {
        name: String,
        index: Expr,
        value: Expr,
    },
    Expr(Expr),
    If {
        cond: Expr,
        then_body: Vec<Stmt>,
        else_body: Vec<Stmt>,
    },
    While {
        cond: Expr,
        body: Vec<Stmt>,
    },
    For {
        name: String,
        iter: Expr,
        body: Vec<Stmt>,
    },
    FnDef {
        name: String,
        params: Vec<String>,
        body: Vec<Stmt>,
    },
    Return(Option<Expr>),
    Break,
    Continue,
}

pub fn is_keyword(word: &str) -> bool {
    matches!(
        word,
        "მოდი"
            | "ცვლადი"
            | "თუ"
            | "სხვა"
            | "სანამ"
            | "ფუნქცია"
            | "დააბრუნე"
            | "თითოეული"
            | "შიგნით"
            | "ჭეშმარიტი"
            | "მცდარი"
            | "არაფერი"
            | "და"
            | "ან"
            | "არა"
            | "შეწყვიტე"
            | "გააგრძელე"
    )
}

fn push_token(out: &mut Vec<SpannedToken>, token: Token, line: usize) {
    out.push(SpannedToken { token, line });
}

pub fn lex(source: &str) -> Result<Vec<SpannedToken>, ParseError> {
    let chars: Vec<char> = source.chars().collect();
    let mut out: Vec<SpannedToken> = Vec::new();
    let mut i = 0usize;
    let mut line = 1usize;

    while i < chars.len() {
        let c = chars[i];
        if c == ' ' || c == '\t' || c == '\r' {
            i += 1;
            continue;
        }
        if c == '\n' {
            push_token(&mut out, Token::Newline, line);
            line += 1;
            i += 1;
            continue;
        }
        if c == '#' {
            while i < chars.len() && chars[i] != '\n' {
                i += 1;
            }
            continue;
        }
        if c == '"' {
            let start_line = line;
            i += 1;
            let mut s = String::new();
            let mut closed = false;
            while i < chars.len() {
                let ch = chars[i];
                if ch == '"' {
                    i += 1;
                    closed = true;
                    break;
                }
                if ch == '\\' {
                    i += 1;
                    if i >= chars.len() {
                        return Err(ParseError::new(start_line, "unfinished string escape"));
                    }
                    let esc = chars[i];
                    i += 1;
                    match esc {
                        'n' => s.push('\n'),
                        't' => s.push('\t'),
                        'r' => s.push('\r'),
                        '0' => s.push('\0'),
                        '\\' => s.push('\\'),
                        '"' => s.push('"'),
                        'u' => {
                            let mut hex = String::new();
                            if i < chars.len() && chars[i] == '{' {
                                i += 1;
                                while i < chars.len() && chars[i] != '}' {
                                    hex.push(chars[i]);
                                    i += 1;
                                }
                                if i >= chars.len() || chars[i] != '}' {
                                    return Err(ParseError::new(
                                        start_line,
                                        "unfinished \\u{...} escape",
                                    ));
                                }
                                i += 1;
                            } else {
                                for _ in 0..4 {
                                    if i >= chars.len() {
                                        return Err(ParseError::new(
                                            start_line,
                                            "unfinished \\uXXXX escape",
                                        ));
                                    }
                                    hex.push(chars[i]);
                                    i += 1;
                                }
                            }
                            let code = u32::from_str_radix(&hex, 16).map_err(|_| {
                                ParseError::new(start_line, "invalid unicode escape")
                            })?;
                            match char::from_u32(code) {
                                Some(ch) => s.push(ch),
                                None => {
                                    return Err(ParseError::new(
                                        start_line,
                                        "invalid unicode code point",
                                    ))
                                }
                            }
                        }
                        other => {
                            return Err(ParseError::new(
                                start_line,
                                format!("unknown escape \\{}", other),
                            ))
                        }
                    }
                    continue;
                }
                if ch == '\n' {
                    line += 1;
                }
                s.push(ch);
                i += 1;
            }
            if !closed {
                return Err(ParseError::new(start_line, "unfinished string literal"));
            }
            push_token(&mut out, Token::Str(s), start_line);
            continue;
        }
        if c.is_ascii_digit() {
            let start_line = line;
            let mut text = String::new();
            while i < chars.len() && chars[i].is_ascii_digit() {
                text.push(chars[i]);
                i += 1;
            }
            let n: i64 = text
                .parse()
                .map_err(|_| ParseError::new(start_line, format!("integer '{}' is too large", text)))?;
            push_token(&mut out, Token::Num(n), start_line);
            continue;
        }
        if c.is_alphabetic() || c == '_' {
            let start_line = line;
            let mut text = String::new();
            while i < chars.len() && (chars[i].is_alphanumeric() || chars[i] == '_') {
                text.push(chars[i]);
                i += 1;
            }
            push_token(&mut out, Token::Word(text), start_line);
            continue;
        }

        let start_line = line;
        let two: Option<(char, char)> = if i + 1 < chars.len() {
            Some((c, chars[i + 1]))
        } else {
            None
        };
        if let Some((a, b)) = two {
            let token = match (a, b) {
                ('=', '=') => Some(Token::EqEq),
                ('!', '=') => Some(Token::NotEq),
                ('<', '=') => Some(Token::Le),
                ('>', '=') => Some(Token::Ge),
                ('&', '&') => Some(Token::Word("და".to_string())),
                ('|', '|') => Some(Token::Word("ან".to_string())),
                _ => None,
            };
            if let Some(tok) = token {
                push_token(&mut out, tok, start_line);
                i += 2;
                continue;
            }
        }

        let token = match c {
            '+' => Token::Plus,
            '-' => Token::Minus,
            '*' => Token::Star,
            '/' => Token::Slash,
            '%' => Token::Percent,
            '=' => Token::Eq,
            '!' => Token::Bang,
            '<' => Token::Lt,
            '>' => Token::Gt,
            '(' => Token::LParen,
            ')' => Token::RParen,
            '{' => Token::LBrace,
            '}' => Token::RBrace,
            '[' => Token::LBracket,
            ']' => Token::RBracket,
            ',' => Token::Comma,
            ';' => {
                push_token(&mut out, Token::Newline, start_line);
                i += 1;
                continue;
            }
            other => {
                return Err(ParseError::new(
                    start_line,
                    format!("unexpected character '{}'", other),
                ))
            }
        };
        push_token(&mut out, token, start_line);
        i += 1;
    }

    push_token(&mut out, Token::Eof, line);
    Ok(out)
}

struct Parser {
    tokens: Vec<SpannedToken>,
    pos: usize,
}

impl Parser {
    fn new(tokens: Vec<SpannedToken>) -> Parser {
        Parser { tokens, pos: 0 }
    }

    fn peek(&self) -> &Token {
        &self.tokens[self.pos].token
    }

    fn line(&self) -> usize {
        self.tokens[self.pos].line
    }

    fn advance(&mut self) -> Token {
        let token = self.tokens[self.pos].token.clone();
        if self.pos + 1 < self.tokens.len() {
            self.pos += 1;
        }
        token
    }

    fn at(&self, token: &Token) -> bool {
        self.peek() == token
    }

    fn eat(&mut self, token: &Token) -> bool {
        if self.at(token) {
            self.advance();
            true
        } else {
            false
        }
    }

    fn at_word(&self, word: &str) -> bool {
        matches!(self.peek(), Token::Word(w) if w == word)
    }

    fn eat_word(&mut self, word: &str) -> bool {
        if self.at_word(word) {
            self.advance();
            true
        } else {
            false
        }
    }

    fn expect(&mut self, token: &Token, what: &str) -> Result<(), ParseError> {
        if self.at(token) {
            self.advance();
            Ok(())
        } else {
            Err(ParseError::new(
                self.line(),
                format!("expected {}, found {}", what, self.peek()),
            ))
        }
    }

    fn expect_word(&mut self, word: &str) -> Result<(), ParseError> {
        if self.at_word(word) {
            self.advance();
            Ok(())
        } else {
            Err(ParseError::new(
                self.line(),
                format!("expected '{}', found {}", word, self.peek()),
            ))
        }
    }

    fn expect_ident(&mut self) -> Result<String, ParseError> {
        match self.peek().clone() {
            Token::Word(name) => {
                if is_keyword(&name) {
                    Err(ParseError::new(
                        self.line(),
                        format!("'{}' is a keyword, not a name", name),
                    ))
                } else {
                    self.advance();
                    Ok(name)
                }
            }
            other => Err(ParseError::new(
                self.line(),
                format!("expected a name, found {}", other),
            )),
        }
    }

    fn skip_newlines(&mut self) {
        while matches!(self.peek(), Token::Newline) {
            self.advance();
        }
    }

    fn parse_program(&mut self) -> Result<Vec<Stmt>, ParseError> {
        let mut out = Vec::new();
        self.skip_newlines();
        while !matches!(self.peek(), Token::Eof) {
            out.push(self.parse_stmt()?);
            self.skip_newlines();
        }
        Ok(out)
    }

    fn parse_block(&mut self) -> Result<Vec<Stmt>, ParseError> {
        let mut out = Vec::new();
        self.skip_newlines();
        while !matches!(self.peek(), Token::RBrace | Token::Eof) {
            out.push(self.parse_stmt()?);
            self.skip_newlines();
        }
        if matches!(self.peek(), Token::Eof) {
            return Err(ParseError::new(self.line(), "unfinished block: expected '}'"));
        }
        self.expect(&Token::RBrace, "'}'")?;
        Ok(out)
    }

    fn parse_stmt(&mut self) -> Result<Stmt, ParseError> {
        self.skip_newlines();
        let line = self.line();
        if self.at_word("მოდი") || self.at_word("ცვლადი") {
            let mutable = self.at_word("ცვლადი");
            self.advance();
            let name = self.expect_ident()?;
            self.expect(&Token::Eq, "'='")?;
            let value = self.parse_expr()?;
            return Ok(Stmt {
                line,
                kind: StmtKind::Let {
                    name,
                    value,
                    mutable,
                },
            });
        }
        if self.at_word("თუ") {
            return self.parse_if();
        }
        if self.at_word("სანამ") {
            self.advance();
            let cond = self.parse_expr()?;
            self.skip_newlines();
            self.expect(&Token::LBrace, "'{'")?;
            let body = self.parse_block()?;
            return Ok(Stmt {
                line,
                kind: StmtKind::While { cond, body },
            });
        }
        if self.at_word("თითოეული") {
            self.advance();
            let name = self.expect_ident()?;
            self.expect_word("შიგნით")?;
            let iter = self.parse_expr()?;
            self.skip_newlines();
            self.expect(&Token::LBrace, "'{'")?;
            let body = self.parse_block()?;
            return Ok(Stmt {
                line,
                kind: StmtKind::For { name, iter, body },
            });
        }
        if self.at_word("ფუნქცია") {
            self.advance();
            let name = self.expect_ident()?;
            self.expect(&Token::LParen, "'(' after function name")?;
            let mut params = Vec::new();
            self.skip_newlines();
            if !self.at(&Token::RParen) {
                loop {
                    params.push(self.expect_ident()?);
                    self.skip_newlines();
                    if self.eat(&Token::Comma) {
                        self.skip_newlines();
                        continue;
                    }
                    break;
                }
            }
            self.expect(&Token::RParen, "')'")?;
            self.skip_newlines();
            self.expect(&Token::LBrace, "'{'")?;
            let body = self.parse_block()?;
            return Ok(Stmt {
                line,
                kind: StmtKind::FnDef {
                    name,
                    params,
                    body,
                },
            });
        }
        if self.at_word("დააბრუნე") {
            self.advance();
            let value = if matches!(self.peek(), Token::Newline | Token::RBrace | Token::Eof) {
                None
            } else {
                Some(self.parse_expr()?)
            };
            return Ok(Stmt {
                line,
                kind: StmtKind::Return(value),
            });
        }
        if self.at_word("შეწყვიტე") {
            self.advance();
            return Ok(Stmt {
                line,
                kind: StmtKind::Break,
            });
        }
        if self.at_word("გააგრძელე") {
            self.advance();
            return Ok(Stmt {
                line,
                kind: StmtKind::Continue,
            });
        }

        let expr = self.parse_expr()?;
        if self.eat(&Token::Eq) {
            let value = self.parse_expr()?;
            match expr {
                Expr::Var(name) => Ok(Stmt {
                    line,
                    kind: StmtKind::Assign { name, value },
                }),
                Expr::Index { target, index } => match *target {
                    Expr::Var(name) => Ok(Stmt {
                        line,
                        kind: StmtKind::IndexAssign {
                            name,
                            index: *index,
                            value,
                        },
                    }),
                    _ => Err(ParseError::new(
                        line,
                        "only a name or name[index] can be assigned",
                    )),
                },
                _ => Err(ParseError::new(
                    line,
                    "only a name or name[index] can be assigned",
                )),
            }
        } else {
            Ok(Stmt {
                line,
                kind: StmtKind::Expr(expr),
            })
        }
    }

    fn parse_if(&mut self) -> Result<Stmt, ParseError> {
        let line = self.line();
        self.expect_word("თუ")?;
        let cond = self.parse_expr()?;
        self.skip_newlines();
        self.expect(&Token::LBrace, "'{' after 'თუ' condition")?;
        let then_body = self.parse_block()?;
        self.skip_newlines();
        let mut else_body = Vec::new();
        if self.at_word("სხვა") {
            self.advance();
            self.skip_newlines();
            if self.at_word("თუ") {
                else_body.push(self.parse_if()?);
            } else {
                self.expect(&Token::LBrace, "'{' after 'სხვა'")?;
                else_body = self.parse_block()?;
            }
        }
        Ok(Stmt {
            line,
            kind: StmtKind::If {
                cond,
                then_body,
                else_body,
            },
        })
    }

    fn parse_expr(&mut self) -> Result<Expr, ParseError> {
        self.parse_or()
    }

    fn parse_or(&mut self) -> Result<Expr, ParseError> {
        let mut expr = self.parse_and()?;
        while self.eat_word("ან") {
            self.skip_newlines();
            let right = self.parse_and()?;
            expr = Expr::Binary {
                op: BinOp::Or,
                left: Box::new(expr),
                right: Box::new(right),
            };
        }
        Ok(expr)
    }

    fn parse_and(&mut self) -> Result<Expr, ParseError> {
        let mut expr = self.parse_eq()?;
        while self.eat_word("და") {
            self.skip_newlines();
            let right = self.parse_eq()?;
            expr = Expr::Binary {
                op: BinOp::And,
                left: Box::new(expr),
                right: Box::new(right),
            };
        }
        Ok(expr)
    }

    fn parse_eq(&mut self) -> Result<Expr, ParseError> {
        let mut expr = self.parse_cmp()?;
        loop {
            let op = if self.eat(&Token::EqEq) {
                BinOp::Eq
            } else if self.eat(&Token::NotEq) {
                BinOp::Ne
            } else {
                break;
            };
            let right = self.parse_cmp()?;
            expr = Expr::Binary {
                op,
                left: Box::new(expr),
                right: Box::new(right),
            };
        }
        Ok(expr)
    }

    fn parse_cmp(&mut self) -> Result<Expr, ParseError> {
        let mut expr = self.parse_add()?;
        loop {
            let op = if self.eat(&Token::Le) {
                BinOp::Le
            } else if self.eat(&Token::Lt) {
                BinOp::Lt
            } else if self.eat(&Token::Ge) {
                BinOp::Ge
            } else if self.eat(&Token::Gt) {
                BinOp::Gt
            } else {
                break;
            };
            let right = self.parse_add()?;
            expr = Expr::Binary {
                op,
                left: Box::new(expr),
                right: Box::new(right),
            };
        }
        Ok(expr)
    }

    fn parse_add(&mut self) -> Result<Expr, ParseError> {
        let mut expr = self.parse_mul()?;
        loop {
            let op = if self.eat(&Token::Plus) {
                BinOp::Add
            } else if self.eat(&Token::Minus) {
                BinOp::Sub
            } else {
                break;
            };
            let right = self.parse_mul()?;
            expr = Expr::Binary {
                op,
                left: Box::new(expr),
                right: Box::new(right),
            };
        }
        Ok(expr)
    }

    fn parse_mul(&mut self) -> Result<Expr, ParseError> {
        let mut expr = self.parse_unary()?;
        loop {
            let op = if self.eat(&Token::Star) {
                BinOp::Mul
            } else if self.eat(&Token::Slash) {
                BinOp::Div
            } else if self.eat(&Token::Percent) {
                BinOp::Mod
            } else {
                break;
            };
            let right = self.parse_unary()?;
            expr = Expr::Binary {
                op,
                left: Box::new(expr),
                right: Box::new(right),
            };
        }
        Ok(expr)
    }

    fn parse_unary(&mut self) -> Result<Expr, ParseError> {
        if self.eat(&Token::Bang) || self.eat_word("არა") {
            let expr = self.parse_unary()?;
            return Ok(Expr::Unary {
                op: UnOp::Not,
                expr: Box::new(expr),
            });
        }
        if self.eat(&Token::Minus) {
            let expr = self.parse_unary()?;
            return Ok(Expr::Unary {
                op: UnOp::Neg,
                expr: Box::new(expr),
            });
        }
        self.parse_postfix()
    }

    fn parse_postfix(&mut self) -> Result<Expr, ParseError> {
        let mut expr = self.parse_primary()?;
        while self.eat(&Token::LBracket) {
            let index = self.parse_expr()?;
            self.skip_newlines();
            self.expect(&Token::RBracket, "']'")?;
            expr = Expr::Index {
                target: Box::new(expr),
                index: Box::new(index),
            };
        }
        Ok(expr)
    }

    fn parse_primary(&mut self) -> Result<Expr, ParseError> {
        let line = self.line();
        match self.peek().clone() {
            Token::Num(n) => {
                self.advance();
                Ok(Expr::Num(n))
            }
            Token::Str(s) => {
                self.advance();
                Ok(Expr::Str(s))
            }
            Token::Word(name) => {
                if name == "ჭეშმარიტი" {
                    self.advance();
                    return Ok(Expr::Bool(true));
                }
                if name == "მცდარი" {
                    self.advance();
                    return Ok(Expr::Bool(false));
                }
                if name == "არაფერი" {
                    self.advance();
                    return Ok(Expr::Nil);
                }
                if is_keyword(&name) {
                    return Err(ParseError::new(
                        line,
                        format!("unexpected keyword '{}' in an expression", name),
                    ));
                }
                self.advance();
                if self.eat(&Token::LParen) {
                    let mut args = Vec::new();
                    self.skip_newlines();
                    if !self.at(&Token::RParen) {
                        loop {
                            args.push(self.parse_expr()?);
                            self.skip_newlines();
                            if self.eat(&Token::Comma) {
                                self.skip_newlines();
                                continue;
                            }
                            break;
                        }
                    }
                    self.expect(&Token::RParen, "')'")?;
                    Ok(Expr::Call { name, args })
                } else {
                    Ok(Expr::Var(name))
                }
            }
            Token::LParen => {
                self.advance();
                self.skip_newlines();
                let expr = self.parse_expr()?;
                self.skip_newlines();
                self.expect(&Token::RParen, "')'")?;
                Ok(expr)
            }
            Token::LBracket => {
                self.advance();
                let mut items = Vec::new();
                self.skip_newlines();
                if !self.at(&Token::RBracket) {
                    loop {
                        items.push(self.parse_expr()?);
                        self.skip_newlines();
                        if self.eat(&Token::Comma) {
                            self.skip_newlines();
                            continue;
                        }
                        break;
                    }
                }
                self.expect(&Token::RBracket, "']'")?;
                Ok(Expr::List(items))
            }
            other => Err(ParseError::new(
                line,
                format!("expected an expression, found {}", other),
            )),
        }
    }
}

pub fn parse(source: &str) -> Result<Vec<Stmt>, ParseError> {
    let tokens = lex(source)?;
    let mut parser = Parser::new(tokens);
    parser.parse_program()
}
