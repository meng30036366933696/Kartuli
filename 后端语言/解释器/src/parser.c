/* Recursive-descent statement parser and precedence-climbing expression parser
 * for Kartuli.  The grammar is documented in 文档/语法规则.md and matches this
 * code: End-style blocks, newline/semicolon separators, immutable `მოდი`,
 * mutable `ცვლადი`, lambdas (`ფუნქცია(...) ... დასასრული`), and assignments
 * only as statements. */
#include "kartuli.h"

#include <stdarg.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef struct Parser {
    Arena *arena;
    Token *toks;
    size_t count;
    size_t pos;
    Error *err;
    jmp_buf jmp;
} Parser;

typedef struct StmtVec {
    Stmt **items;
    size_t len;
    size_t cap;
} StmtVec;

typedef struct ExprVec {
    Expr **items;
    size_t len;
    size_t cap;
} ExprVec;

typedef struct NameVec {
    const char **items;
    size_t len;
    size_t cap;
} NameVec;

static void parse_fail_at(Parser *p, int line, bool incomplete, const char *fmt,
                          ...) __attribute__((noreturn, format(printf, 4, 5)));

static void parse_fail_at(Parser *p, int line, bool incomplete, const char *fmt,
                          ...) {
    va_list ap;
    p->err->line = line;
    p->err->incomplete = incomplete;
    va_start(ap, fmt);
    vsnprintf(p->err->message, sizeof(p->err->message), fmt, ap);
    va_end(ap);
    longjmp(p->jmp, 1);
}

static Token *peek_at(Parser *p, size_t off) {
    size_t i = p->pos + off;
    if (i >= p->count) i = p->count - 1;
    return &p->toks[i];
}

static Token *peek(Parser *p) { return peek_at(p, 0); }

static int cur_line(Parser *p) { return peek(p)->line; }

static bool at_eof(Parser *p) { return peek(p)->kind == T_EOF; }

static void fail_cur(Parser *p, const char *fmt, ...)
    __attribute__((noreturn, format(printf, 2, 3)));

static void fail_cur(Parser *p, const char *fmt, ...) {
    va_list ap;
    Token *t = peek(p);
    p->err->line = t->line;
    p->err->incomplete = (t->kind == T_EOF);
    va_start(ap, fmt);
    vsnprintf(p->err->message, sizeof(p->err->message), fmt, ap);
    va_end(ap);
    longjmp(p->jmp, 1);
}

static bool is_kw(Parser *p, const char *kw, size_t off) {
    Token *t = peek_at(p, off);
    return t->kind == T_IDENT && t->text && strcmp(t->text, kw) == 0;
}

static bool consume_kw(Parser *p, const char *kw) {
    if (is_kw(p, kw, 0)) {
        p->pos += 1;
        return true;
    }
    return false;
}

static void bump(Parser *p) {
    if (p->pos + 1 < p->count) p->pos += 1;
}

static void skip_newlines(Parser *p) {
    while (peek(p)->kind == T_NEWLINE) bump(p);
}

static void skip_seps(Parser *p) {
    while (peek(p)->kind == T_NEWLINE || peek(p)->kind == T_SEMI) bump(p);
}

static void expect(Parser *p, TokenKind kind, const char *what) {
    if (peek(p)->kind == kind) {
        bump(p);
        return;
    }
    fail_cur(p, "expected %s", what);
}

static const char *expect_ident(Parser *p, const char *what) {
    Token *t = peek(p);
    if (t->kind != T_IDENT) fail_cur(p, "expected %s", what);
    const char *name = t->text;
    bump(p);
    return name;
}

static Expr *new_expr(Parser *p, int line, ExprKind kind) {
    Expr *e = arena_alloc(p->arena, sizeof(Expr));
    e->line = line;
    e->kind = kind;
    return e;
}

static Stmt *new_stmt(Parser *p, int line, StmtKind kind) {
    Stmt *s = arena_alloc(p->arena, sizeof(Stmt));
    s->line = line;
    s->kind = kind;
    return s;
}

static void push_stmt(Parser *p, StmtVec *v, Stmt *s) {
    if (v->len == v->cap) {
        size_t nc = v->cap ? v->cap * 2 : 8;
        Stmt **items = arena_alloc(p->arena, nc * sizeof(Stmt *));
        if (v->items) memcpy(items, v->items, v->len * sizeof(Stmt *));
        v->items = items;
        v->cap = nc;
    }
    v->items[v->len++] = s;
}

static void push_expr(Parser *p, ExprVec *v, Expr *e) {
    if (v->len == v->cap) {
        size_t nc = v->cap ? v->cap * 2 : 8;
        Expr **items = arena_alloc(p->arena, nc * sizeof(Expr *));
        if (v->items) memcpy(items, v->items, v->len * sizeof(Expr *));
        v->items = items;
        v->cap = nc;
    }
    v->items[v->len++] = e;
}

static void push_name(Parser *p, NameVec *v, const char *name) {
    if (v->len == v->cap) {
        size_t nc = v->cap ? v->cap * 2 : 8;
        const char **items = arena_alloc(p->arena, nc * sizeof(const char *));
        if (v->items) memcpy(items, v->items, v->len * sizeof(const char *));
        v->items = items;
        v->cap = nc;
    }
    v->items[v->len++] = name;
}

static Block *block_take(Parser *p, StmtVec *v) {
    Block *b = arena_alloc(p->arena, sizeof(Block));
    b->items = v->items;
    b->count = v->len;
    return b;
}

static const char **names_take(Parser *p, NameVec *v, size_t *count) {
    (void)p;
    *count = v->len;
    return v->items;
}

static bool at_block_end(Parser *p) {
    return at_eof(p) || is_kw(p, "დასასრული", 0);
}

static Block *parse_block_until(Parser *p, bool stop_at_else);
static Expr *parse_expr(Parser *p);
static Stmt *parse_stmt(Parser *p);
static void parse_params(Parser *p, const char ***out_names, size_t *out_count);

/* A block in End style.  `stop_at_else` is used for the `then` branch of an
 * if statement; the keyword itself is never consumed here. */
static Block *parse_block_until(Parser *p, bool stop_at_else) {
    StmtVec v = {0};
    for (;;) {
        skip_seps(p);
        if (at_eof(p)) {
            fail_cur(p, "unclosed end block");
        }
        if (is_kw(p, "დასასრული", 0)) break;
        if (stop_at_else && is_kw(p, "სხვა", 0)) break;
        push_stmt(p, &v, parse_stmt(p));
    }
    return block_take(p, &v);
}

static Block *parse_block(Parser *p) {
    skip_newlines(p);
    Block *b = parse_block_until(p, false);
    consume_kw(p, "დასასრული");
    return b;
}

/* No type annotations are enabled in Kartuli, so any `: Type` or `-> Type`
 * is rejected with a clear message instead of being silently ignored. */
static void parse_type(Parser *p) {
    const char *name = expect_ident(p, "type name");
    parse_fail_at(p, cur_line(p), false, "unknown type '%s'", name);
}

static void parse_params(Parser *p, const char ***out_names, size_t *out_count) {
    expect(p, T_LPAREN, "'('");
    skip_newlines(p);
    NameVec names = {0};
    if (peek(p)->kind == T_RPAREN) {
        bump(p);
        *out_names = names_take(p, &names, out_count);
        return;
    }
    for (;;) {
        skip_newlines(p);
        const char *name = expect_ident(p, "parameter name");
        if (peek(p)->kind == T_COLON) {
            bump(p);
            parse_type(p);
        }
        push_name(p, &names, name);
        skip_newlines(p);
        if (peek(p)->kind == T_COMMA) {
            bump(p);
            skip_newlines(p);
            if (peek(p)->kind == T_RPAREN) {
                bump(p);
                break;
            }
        } else if (peek(p)->kind == T_RPAREN) {
            bump(p);
            break;
        } else {
            fail_cur(p, "expected ',' or ')' in parameter list");
        }
    }
    *out_names = names_take(p, &names, out_count);
}

static Stmt *parse_let(Parser *p) {
    int line = cur_line(p);
    bool is_mutable = is_kw(p, "ცვლადი", 0);
    bump(p);
    const char *name = expect_ident(p, "variable name");
    if (peek(p)->kind == T_COLON) {
        bump(p);
        parse_type(p);
    }
    if (peek(p)->kind != T_ASSIGN) {
        parse_fail_at(p, line, false, "variable declaration needs an assignment");
    }
    bump(p);
    skip_newlines(p);
    Expr *value = parse_expr(p);
    Stmt *s = new_stmt(p, line, S_LET);
    s->as.let.name = name;
    s->as.let.value = value;
    s->as.let.mutable_binding = is_mutable;
    return s;
}

static Stmt *parse_stmt(Parser *p) {
    int line = cur_line(p);
    if (at_block_end(p)) {
        fail_cur(p, "unexpected end of block");
    }
    if (is_kw(p, "თუ", 0)) {
        bump(p);
        Expr *cond = parse_expr(p);
        consume_kw(p, "მაშინ");
        skip_newlines(p);
        Block *then_body = parse_block_until(p, true);
        Block *else_body = NULL;
        if (consume_kw(p, "სხვა")) {
            else_body = parse_block_until(p, false);
        }
        if (!consume_kw(p, "დასასრული")) {
            fail_cur(p, "expected end-of-if keyword");
        }
        Stmt *s = new_stmt(p, line, S_IF);
        s->as.if_stmt.cond = cond;
        s->as.if_stmt.then_body = then_body;
        s->as.if_stmt.else_body = else_body;
        return s;
    }
    if (is_kw(p, "სანამ", 0)) {
        bump(p);
        Expr *cond = parse_expr(p);
        consume_kw(p, "გააკეთე");
        skip_newlines(p);
        Block *body = parse_block_until(p, false);
        if (!consume_kw(p, "დასასრული")) {
            fail_cur(p, "expected end-of-loop keyword");
        }
        Stmt *s = new_stmt(p, line, S_WHILE);
        s->as.while_stmt.cond = cond;
        s->as.while_stmt.body = body;
        return s;
    }
    if (is_kw(p, "თითოეული", 0)) {
        bump(p);
        const char *name = expect_ident(p, "loop variable");
        if (!consume_kw(p, "შიგნით")) {
            parse_fail_at(p, line, false, "expected 'in' after loop variable");
        }
        Expr *iter = parse_expr(p);
        consume_kw(p, "გააკეთე");
        skip_newlines(p);
        Block *body = parse_block_until(p, false);
        if (!consume_kw(p, "დასასრული")) {
            fail_cur(p, "expected end-of-loop keyword");
        }
        Stmt *s = new_stmt(p, line, S_FOR);
        s->as.for_stmt.name = name;
        s->as.for_stmt.iter = iter;
        s->as.for_stmt.body = body;
        return s;
    }
    if (is_kw(p, "ფუნქცია", 0) && peek_at(p, 1)->kind == T_IDENT &&
        peek_at(p, 2)->kind == T_LPAREN) {
        bump(p);
        const char *name = expect_ident(p, "function name");
        const char **params = NULL;
        size_t nparams = 0;
        parse_params(p, &params, &nparams);
        if (peek(p)->kind == T_ARROW) {
            bump(p);
            parse_type(p);
        }
        skip_newlines(p);
        Block *body = parse_block(p);
        Stmt *s = new_stmt(p, line, S_FUNCDEF);
        s->as.funcdef.name = name;
        s->as.funcdef.params = params;
        s->as.funcdef.nparams = nparams;
        s->as.funcdef.body = body;
        return s;
    }
    if (is_kw(p, "ცვლადი", 0) || is_kw(p, "მოდი", 0)) {
        return parse_let(p);
    }
    if (is_kw(p, "დააბრუნე", 0)) {
        bump(p);
        Expr *value = NULL;
        if (!(peek(p)->kind == T_NEWLINE || peek(p)->kind == T_SEMI ||
              peek(p)->kind == T_RBRACE || peek(p)->kind == T_EOF ||
              is_kw(p, "დასასრული", 0) || is_kw(p, "სხვა", 0))) {
            value = parse_expr(p);
        }
        Stmt *s = new_stmt(p, line, S_RETURN);
        s->as.return_value = value;
        return s;
    }
    if (is_kw(p, "შეწყვიტე", 0)) {
        bump(p);
        return new_stmt(p, line, S_BREAK);
    }
    if (is_kw(p, "გააგრძელე", 0)) {
        bump(p);
        return new_stmt(p, line, S_CONTINUE);
    }

    Expr *lhs = parse_expr(p);
    if (peek(p)->kind == T_ASSIGN) {
        bump(p);
        skip_newlines(p);
        Expr *rhs = parse_expr(p);
        if (!(lhs->kind == E_VAR || lhs->kind == E_INDEX)) {
            parse_fail_at(p, line, false, "invalid assignment target");
        }
        Stmt *s = new_stmt(p, line, S_ASSIGN);
        s->as.assign.target = lhs;
        s->as.assign.value = rhs;
        return s;
    }
    Stmt *s = new_stmt(p, line, S_EXPR);
    s->as.expr = lhs;
    return s;
}

static bool binary_op_at(Parser *p, BinOp *out_op, int *out_prec) {
    Token *t = peek(p);
    switch (t->kind) {
    case T_PIPEPIPE: *out_op = B_OR; *out_prec = 1; return true;
    case T_AMPAMP: *out_op = B_AND; *out_prec = 2; return true;
    case T_PIPE: *out_op = B_BITOR; *out_prec = 3; return true;
    case T_CARET: *out_op = B_BITXOR; *out_prec = 4; return true;
    case T_AMP: *out_op = B_BITAND; *out_prec = 5; return true;
    case T_EQEQ: *out_op = B_EQ; *out_prec = 6; return true;
    case T_NEQ: *out_op = B_NE; *out_prec = 6; return true;
    case T_LT: *out_op = B_LT; *out_prec = 7; return true;
    case T_LE: *out_op = B_LE; *out_prec = 7; return true;
    case T_GT: *out_op = B_GT; *out_prec = 7; return true;
    case T_GE: *out_op = B_GE; *out_prec = 7; return true;
    case T_SHL: *out_op = B_SHL; *out_prec = 8; return true;
    case T_SHR: *out_op = B_SHR; *out_prec = 8; return true;
    case T_PLUS: *out_op = B_ADD; *out_prec = 9; return true;
    case T_MINUS: *out_op = B_SUB; *out_prec = 9; return true;
    case T_STAR: *out_op = B_MUL; *out_prec = 10; return true;
    case T_SLASH: *out_op = B_DIV; *out_prec = 10; return true;
    case T_PERCENT: *out_op = B_MOD; *out_prec = 10; return true;
    case T_STARSTAR: *out_op = B_POW; *out_prec = 12; return true;
    case T_IDENT:
        if (t->text && strcmp(t->text, "და") == 0) {
            *out_op = B_AND; *out_prec = 2; return true;
        }
        if (t->text && strcmp(t->text, "ან") == 0) {
            *out_op = B_OR; *out_prec = 1; return true;
        }
        return false;
    default:
        return false;
    }
}

static Expr *parse_primary(Parser *p);
static Expr *parse_unary(Parser *p);
static Expr *parse_postfix(Parser *p);

static Expr *parse_binary(Parser *p, int min_prec) {
    Expr *lhs = parse_unary(p);
    for (;;) {
        BinOp op;
        int prec;
        if (!binary_op_at(p, &op, &prec)) break;
        if (prec < min_prec) break;
        int line = cur_line(p);
        bump(p);
        skip_newlines(p);
        Expr *rhs = (op == B_POW) ? parse_binary(p, prec) : parse_binary(p, prec + 1);
        Expr *e = new_expr(p, line, E_BINARY);
        e->as.binary.op = op;
        e->as.binary.left = lhs;
        e->as.binary.right = rhs;
        lhs = e;
    }
    return lhs;
}

static Expr *parse_unary(Parser *p) {
    int line = cur_line(p);
    UnOp op;
    bool have = true;
    Token *t = peek(p);
    if (t->kind == T_MINUS) {
        op = U_NEG;
    } else if (t->kind == T_TILDE) {
        op = U_BITNOT;
    } else if (t->kind == T_BANG || (t->kind == T_IDENT && t->text && strcmp(t->text, "არა") == 0)) {
        op = U_NOT;
    } else {
        have = false;
        op = U_NOT;
    }
    if (have) {
        bump(p);
        skip_newlines(p);
        Expr *inner = parse_unary(p);
        Expr *e = new_expr(p, line, E_UNARY);
        e->as.unary.op = op;
        e->as.unary.inner = inner;
        return e;
    }
    return parse_postfix(p);
}

static Expr *parse_postfix(Parser *p) {
    Expr *e = parse_primary(p);
    for (;;) {
        if (peek(p)->kind == T_LPAREN) {
            int line = cur_line(p);
            bump(p);
            skip_newlines(p);
            ExprVec args = {0};
            if (peek(p)->kind == T_RPAREN) {
                bump(p);
            } else {
                for (;;) {
                    skip_newlines(p);
                    push_expr(p, &args, parse_expr(p));
                    skip_newlines(p);
                    if (peek(p)->kind == T_COMMA) {
                        bump(p);
                        skip_newlines(p);
                        if (peek(p)->kind == T_RPAREN) {
                            bump(p);
                            break;
                        }
                    } else if (peek(p)->kind == T_RPAREN) {
                        bump(p);
                        break;
                    } else {
                        fail_cur(p, "expected ',' or ')' in call");
                    }
                }
            }
            Expr *call = new_expr(p, line, E_CALL);
            call->as.call.callee = e;
            call->as.call.args = args.items;
            call->as.call.argc = args.len;
            e = call;
        } else if (peek(p)->kind == T_LBRACKET) {
            int line = cur_line(p);
            bump(p);
            skip_newlines(p);
            Expr *idx = parse_expr(p);
            skip_newlines(p);
            expect(p, T_RBRACKET, "']'");
            Expr *index = new_expr(p, line, E_INDEX);
            index->as.index.target = e;
            index->as.index.index = idx;
            e = index;
        } else {
            break;
        }
    }
    return e;
}

static Expr *parse_primary(Parser *p) {
    int line = cur_line(p);
    Token *t = peek(p);
    if (t->kind == T_NUM) {
        bump(p);
        Expr *e = new_expr(p, line, E_NUM);
        e->as.text.text = t->text;
        e->as.text.len = t->len;
        return e;
    }
    if (t->kind == T_STR) {
        bump(p);
        Expr *e = new_expr(p, line, E_STR);
        e->as.text.text = t->text;
        e->as.text.len = t->len;
        return e;
    }
    if (t->kind == T_IDENT) {
        const char *name = t->text;
        if (name && strcmp(name, "ჭეშმარიტი") == 0) {
            bump(p);
            Expr *e = new_expr(p, line, E_BOOL);
            e->as.boolean = true;
            return e;
        }
        if (name && strcmp(name, "მცდარი") == 0) {
            bump(p);
            Expr *e = new_expr(p, line, E_BOOL);
            e->as.boolean = false;
            return e;
        }
        if (name && strcmp(name, "არაფერი") == 0) {
            bump(p);
            return new_expr(p, line, E_NIL);
        }
        if (name && strcmp(name, "ფუნქცია") == 0 &&
            peek_at(p, 1)->kind == T_LPAREN) {
            bump(p);
            const char **params = NULL;
            size_t nparams = 0;
            parse_params(p, &params, &nparams);
            if (peek(p)->kind == T_ARROW) {
                bump(p);
                parse_type(p);
            }
            skip_newlines(p);
            Block *body = parse_block(p);
            Expr *e = new_expr(p, line, E_LAMBDA);
            e->as.lambda.params = params;
            e->as.lambda.nparams = nparams;
            e->as.lambda.body = body;
            return e;
        }
        bump(p);
        Expr *e = new_expr(p, line, E_VAR);
        e->as.text.text = name;
        e->as.text.len = strlen(name);
        return e;
    }
    if (t->kind == T_LPAREN) {
        bump(p);
        skip_newlines(p);
        Expr *e = parse_expr(p);
        skip_newlines(p);
        expect(p, T_RPAREN, "')'");
        return e;
    }
    if (t->kind == T_LBRACKET) {
        bump(p);
        skip_newlines(p);
        ExprVec items = {0};
        if (peek(p)->kind == T_RBRACKET) {
            bump(p);
        } else {
            for (;;) {
                skip_newlines(p);
                push_expr(p, &items, parse_expr(p));
                skip_newlines(p);
                if (peek(p)->kind == T_COMMA) {
                    bump(p);
                    skip_newlines(p);
                    if (peek(p)->kind == T_RBRACKET) {
                        bump(p);
                        break;
                    }
                } else if (peek(p)->kind == T_RBRACKET) {
                    bump(p);
                    break;
                } else {
                    fail_cur(p, "expected ',' or ']' in list");
                }
            }
        }
        Expr *e = new_expr(p, line, E_LIST);
        e->as.list.items = items.items;
        e->as.list.count = items.len;
        return e;
    }
    fail_cur(p, "expected an expression");
}

static Expr *parse_expr(Parser *p) { return parse_binary(p, 0); }

static Program *parse_program(Parser *p) {
    StmtVec v = {0};
    for (;;) {
        skip_seps(p);
        if (at_eof(p)) break;
        push_stmt(p, &v, parse_stmt(p));
    }
    Program *prog = arena_alloc(p->arena, sizeof(Program));
    prog->stmts = v.items;
    prog->count = v.len;
    return prog;
}

Program *parse_source(Arena *arena, const char *src, size_t src_len, Error *err) {
    err->line = 0;
    err->incomplete = false;
    err->message[0] = '\0';
    size_t ntokens = 0;
    Token *tokens = lex_source(arena, src, src_len, &ntokens, err);
    if (!tokens) return NULL;

    Parser p;
    memset(&p, 0, sizeof(p));
    p.arena = arena;
    p.toks = tokens;
    p.count = ntokens;
    p.pos = 0;
    p.err = err;
    if (setjmp(p.jmp)) {
        return NULL;
    }
    return parse_program(&p);
}
