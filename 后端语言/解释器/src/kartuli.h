/*
 * Kartuli — a general-purpose programming language written in C.
 *
 * This header is shared by the C implementation of the interpreter:
 *   - lexer.c     UTF-8 lexer (newlines are statement separators)
 *   - parser.c    recursive-descent / precedence-climbing parser
 *   - value.c     reference-counted value model (strings, lists, functions)
 *   - runtime.c   environments, evaluator, calls, errors, the manual heap
 *   - builtins.c  the standard library implemented entirely in C
 *   - main.c      command line, examples and the interactive REPL
 *
 * No external crates, no wrapper scripts, no separate runtime: the executable is
 * a single native binary built from these C sources.
 */
#ifndef KARTULI_H
#define KARTULI_H

#include <setjmp.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#define KARTULI_ERROR_CAP 1024

/* -------------------------------------------------------------------------- */
/* Diagnostics                                                                */
/* -------------------------------------------------------------------------- */

typedef struct Error {
    int line;
    bool incomplete; /* true when failure happened at EOF (REPL asks for more) */
    char message[KARTULI_ERROR_CAP];
} Error;

void error_set(Error *err, int line, bool incomplete, const char *fmt, ...);

/* -------------------------------------------------------------------------- */
/* Arena (AST, tokens and interned names live for the interpreter's lifetime) */
/* -------------------------------------------------------------------------- */

typedef struct ArenaBlock {
    struct ArenaBlock *next;
    size_t used;
    size_t cap;
    max_align_t alignment; /* forces `data` to be suitably aligned for any type */
    unsigned char data[];
} ArenaBlock;

typedef struct Arena {
    ArenaBlock *head;
} Arena;

void arena_init(Arena *a);
void arena_destroy(Arena *a);
void *arena_alloc(Arena *a, size_t size);
char *arena_strndup(Arena *a, const char *s, size_t n);
char *arena_strdup(Arena *a, const char *s);

/* -------------------------------------------------------------------------- */
/* UTF-8                                                                      */
/* -------------------------------------------------------------------------- */

bool utf8_validate(const char *data, size_t len);
size_t utf8_count(const char *data, size_t len);
/* Decode one code point at byte offset i. Returns bytes used, or 0 if invalid. */
int utf8_decode(const unsigned char *s, size_t len, size_t i, uint32_t *cp);
int utf8_encode(uint32_t cp, char out[4]);
/* Unicode full case mapping for one code point; returns number of code points. */
int kartuli_upper(uint32_t cp, uint32_t out[3]);
int kartuli_lower(uint32_t cp, uint32_t out[3]);
size_t utf8_offset_of_char(const char *s, size_t len, size_t char_index);
/* Bounds of the substring left after trimming Unicode whitespace. */
void utf8_trim_bounds(const char *s, size_t len, size_t *start, size_t *end);

/* Dynamic byte buffer. */
typedef struct Buf {
    char *data;
    size_t len;
    size_t cap;
} Buf;

void buf_init(Buf *b);
void buf_free(Buf *b);
void buf_reserve(Buf *b, size_t extra);
void buf_append(Buf *b, const void *data, size_t len);
void buf_append_cstr(Buf *b, const char *s);
void buf_append_char(Buf *b, char c);
void buf_printf(Buf *b, const char *fmt, ...);

/* -------------------------------------------------------------------------- */
/* Tokens                                                                     */
/* -------------------------------------------------------------------------- */

typedef enum TokenKind {
    T_EOF = 0,
    T_IDENT,
    T_NUM,
    T_STR,
    T_NEWLINE,
    T_SEMI,
    T_COMMA,
    T_COLON,
    T_LPAREN,
    T_RPAREN,
    T_LBRACKET,
    T_RBRACKET,
    T_LBRACE,
    T_RBRACE,
    T_PLUS,
    T_MINUS,
    T_STAR,
    T_STARSTAR,
    T_SLASH,
    T_PERCENT,
    T_CARET,
    T_AMP,
    T_AMPAMP,
    T_PIPE,
    T_PIPEPIPE,
    T_TILDE,
    T_BANG,
    T_EQEQ,
    T_NEQ,
    T_LT,
    T_LE,
    T_GT,
    T_GE,
    T_SHL,
    T_SHR,
    T_ARROW,
    T_QUESTION,
    T_ASSIGN,
    T_ASSIGN_COLON,
    T_ASSIGN_LEFT_ARROW,  /* <- */
    T_ASSIGN_BACK_ARROW   /* ← */
} TokenKind;

typedef struct Token {
    TokenKind kind;
    int line;
    const char *text; /* IDENT, NUM, STR payload (arena memory, NUL terminated) */
    size_t len;
} Token;

typedef struct TokenVec {
    Token *items;
    size_t len;
    size_t cap;
} TokenVec;

Token *lex_source(Arena *arena, const char *src, size_t src_len,
                  size_t *out_count, Error *err);

/* -------------------------------------------------------------------------- */
/* AST                                                                        */
/* -------------------------------------------------------------------------- */

typedef struct Expr Expr;
typedef struct Stmt Stmt;

typedef struct Block {
    Stmt **items;
    size_t count;
} Block;

typedef enum UnOp {
    U_NEG,
    U_NOT,
    U_BITNOT
} UnOp;

typedef enum BinOp {
    B_ADD,
    B_SUB,
    B_MUL,
    B_DIV,
    B_MOD,
    B_POW,
    B_EQ,
    B_NE,
    B_LT,
    B_LE,
    B_GT,
    B_GE,
    B_AND,
    B_OR,
    B_BITAND,
    B_BITOR,
    B_BITXOR,
    B_SHL,
    B_SHR
} BinOp;

typedef enum ExprKind {
    E_NUM,
    E_STR,
    E_BOOL,
    E_NIL,
    E_VAR,
    E_LIST,
    E_UNARY,
    E_BINARY,
    E_CALL,
    E_INDEX,
    E_LAMBDA
} ExprKind;

struct Expr {
    int line;
    ExprKind kind;
    union {
        struct {
            const char *text;
            size_t len;
        } text; /* number literal text, string bytes, variable name */
        bool boolean;
        struct {
            Expr **items;
            size_t count;
        } list;
        struct {
            UnOp op;
            Expr *inner;
        } unary;
        struct {
            BinOp op;
            Expr *left;
            Expr *right;
        } binary;
        struct {
            Expr *callee;
            Expr **args;
            size_t argc;
        } call;
        struct {
            Expr *target;
            Expr *index;
        } index;
        struct {
            const char **params;
            size_t nparams;
            Block *body;
        } lambda;
    } as;
};

typedef enum StmtKind {
    S_LET,
    S_ASSIGN,
    S_IF,
    S_WHILE,
    S_FOR,
    S_FUNCDEF,
    S_RETURN,
    S_BREAK,
    S_CONTINUE,
    S_EXPR
} StmtKind;

struct Stmt {
    int line;
    StmtKind kind;
    union {
        struct {
            const char *name;
            Expr *value;
            bool mutable_binding;
        } let;
        struct {
            Expr *target;
            Expr *value;
        } assign;
        struct {
            Expr *cond;
            Block *then_body;
            Block *else_body;
        } if_stmt;
        struct {
            Expr *cond;
            Block *body;
        } while_stmt;
        struct {
            const char *name;
            Expr *iter;
            Block *body;
        } for_stmt;
        struct {
            const char *name;
            const char **params;
            size_t nparams;
            Block *body;
        } funcdef;
        Expr *return_value; /* NULL for bare return */
        Expr *expr;         /* S_EXPR */
    } as;
};

typedef struct Program {
    Stmt **stmts;
    size_t count;
} Program;

Program *parse_source(Arena *arena, const char *src, size_t src_len, Error *err);

/* -------------------------------------------------------------------------- */
/* Values                                                                     */
/* -------------------------------------------------------------------------- */

typedef enum ValueType {
    V_NIL,
    V_BOOL,
    V_NUM,
    V_INT,
    V_STR,
    V_LIST,
    V_BUILTIN,
    V_FUNC,
    V_OVERLOAD,
    V_PTR
} ValueType;

typedef struct Str Str;
typedef struct List List;
typedef struct Function Function;
typedef struct Overload Overload;
typedef struct Env Env;
typedef struct Runtime Runtime;

typedef struct Value {
    ValueType type;
    union {
        bool boolean;
        double num;
        int64_t integer;
        Str *str;
        List *list;
        int builtin;
        Function *func;
        Overload *overload;
        int64_t ptr;
    } as;
} Value;

struct Str {
    int refs;
    size_t len;
    char data[];
};

struct List {
    int refs;
    size_t len;
    size_t cap;
    Value *items;
};

struct Function {
    int refs;
    const char *name;
    int line;
    size_t nparams;
    const char **params;
    Block *body;
    Env *closure;
};

struct Overload {
    int refs;
    size_t len;
    size_t cap;
    Function **fns;
};

Value value_nil(void);
Value value_bool(bool b);
Value value_num(double n);
Value value_int(int64_t n);
Value value_builtin(int id);
Value value_ptr(int64_t id);
Value value_string_buf(const char *data, size_t len);
Value value_string_cstr(const char *s);
Value value_string_take(Str *s);
Value value_list_take(List *l);
Value value_func_take(Function *f);
Value value_overload_take(Overload *o);
Value value_clone(Value v);
void value_retain(Value v);
void value_release(Value v);

Str *str_new(const char *data, size_t len);
void str_retain(Str *s);
void str_release(Str *s);

List *list_new(size_t cap);
void list_retain(List *l);
void list_release(List *l);
void list_push(List *l, Value v);
Value list_get(List *l, size_t i);

/* -------------------------------------------------------------------------- */
/* Environments                                                               */
/* -------------------------------------------------------------------------- */

typedef struct Binding {
    const char *name;
    uint64_t hash;
    Value value;
    bool mutable_binding;
    bool used;
} Binding;

struct Env {
    int refs;
    struct Env *parent;
    Binding *slots;
    size_t cap;
    size_t count;
};

Env *env_new(Env *parent);
void env_retain(Env *e);
void env_release(Env *e);
Binding *env_find(Env *e, const char *name);
void env_define(Env *e, const char *name, Value value, bool mutable_binding);

/* -------------------------------------------------------------------------- */
/* Runtime                                                                    */
/* -------------------------------------------------------------------------- */

typedef struct HeapSlot {
    bool used;
    Value value;
} HeapSlot;

struct Runtime {
    Arena arena;
    Env *globals;
    Buf output;
    HeapSlot *heap;
    size_t heap_cap;
    int64_t next_ptr;
    int depth;
    int steps;
    int max_depth;
    int max_steps;
    jmp_buf error_jmp;
    Error err;
    bool failed;
};

Runtime *runtime_new(void);
void runtime_free(Runtime *rt);
bool runtime_execute(Runtime *rt, Program *program);
void runtime_clear_output(Runtime *rt);
void rt_error(Runtime *rt, int line, const char *fmt, ...)
    __attribute__((noreturn, format(printf, 3, 4)));
void rt_tick(Runtime *rt, int line);

const char *type_name(const Value *v);
void value_format(Runtime *rt, Value v, Buf *out, size_t depth);
Str *value_to_str(Runtime *rt, Value v);
bool rt_truthy(const Value *v);
bool rt_values_equal(Runtime *rt, Value a, Value b, size_t depth);
/* -1/0/1 when comparable; *comparable is false for NaN or mismatched types. */
int rt_value_order(Value a, Value b, bool *comparable);
int rt_compare_values(Runtime *rt, Value a, Value b, int line);
bool rt_as_f64(Value v, double *out);
bool rt_as_i64(Value v, int64_t *out);
Value rt_num_from_size(size_t n);
Value rt_parse_number(Runtime *rt, const char *text, size_t len, int line);
Value rt_binary(Runtime *rt, BinOp op, Value a, Value b, int line);
Value rt_add(Runtime *rt, Value a, Value b, int line);
Value rt_arith(Runtime *rt, BinOp op, Value a, Value b, int line);
Value rt_unary(Runtime *rt, UnOp op, Value v, int line);
Value *rt_iterable_items(Runtime *rt, Value v, size_t *out_count, int line);
Value rt_call(Runtime *rt, Value callee, Value *args, size_t nargs, int line,
              Env *env);
const char *builtin_name(int id);
Value builtin_dispatch(Runtime *rt, int id, Value *args, size_t nargs, int line,
                       Env *env);
void builtins_install(Runtime *rt);

#endif /* KARTULI_H */
