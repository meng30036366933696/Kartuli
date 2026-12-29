/* UTF-8 lexer for Kartuli.  Tokens carry their source line; `//` comments run
 * to the end of the line and newlines are significant statement separators. */
#include "kartuli.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <wctype.h>

typedef struct Lexer {
    Arena *arena;
    const unsigned char *src;
    size_t len;
    size_t i;
    int line;
    Error *err;
    jmp_buf jmp;
    TokenVec tv;
} Lexer;

static void lex_fail(Lexer *lx, int line, const char *fmt, ...)
    __attribute__((noreturn));

static void lex_fail(Lexer *lx, int line, const char *fmt, ...) {
    va_list ap;
    lx->err->line = line;
    lx->err->incomplete = false;
    va_start(ap, fmt);
    vsnprintf(lx->err->message, sizeof(lx->err->message), fmt, ap);
    va_end(ap);
    longjmp(lx->jmp, 1);
}

static void tv_push(Lexer *lx, Token t) {
    TokenVec *v = &lx->tv;
    if (v->len == v->cap) {
        size_t cap = v->cap ? v->cap * 2 : 64;
        Token *items = realloc(v->items, cap * sizeof(Token));
        if (!items) {
            fputs("Kartuli: out of memory\n", stderr);
            exit(70);
        }
        v->items = items;
        v->cap = cap;
    }
    v->items[v->len++] = t;
}

/* Unicode Alphabetic (plus `_`) for identifiers.  The process sets a UTF-8
 * ctype locale in main(); the extra ranges keep Georgian, combining marks,
 * Khmer and joiners working even if the locale is unavailable. */
static bool is_ident_start(uint32_t cp) {
    if (cp == '_') return true;
    if (cp < 0x80) return isalpha((int)cp) != 0;
    if (cp >= 0x10A0 && cp <= 0x10FF) return true; /* Georgian */
    if (cp >= 0x1C90 && cp <= 0x1CBF) return true; /* Georgian Mtavruli */
    if (cp >= 0x2D00 && cp <= 0x2D2F) return true; /* Georgian Nuskhuri */
    if (cp >= 0x0300 && cp <= 0x036F) return true; /* combining marks */
    if (cp >= 0x1780 && cp <= 0x17FF) return true; /* Khmer */
    return iswalpha((wint_t)cp) != 0;
}

static bool is_ident_continue(uint32_t cp) {
    if (cp == '_') return true;
    if (cp < 0x80) return isalnum((int)cp) != 0;
    if (cp == 0x200C || cp == 0x200D) return true; /* ZWNJ / ZWJ */
    if (cp >= 0x0300 && cp <= 0x036F) return true;
    if (cp >= 0x1780 && cp <= 0x17FF) return true;
    if (cp >= 0x10A0 && cp <= 0x10FF) return true;
    if (cp >= 0x1C90 && cp <= 0x1CBF) return true;
    if (cp >= 0x2D00 && cp <= 0x2D2F) return true;
    return iswalpha((wint_t)cp) != 0 || iswdigit((wint_t)cp) != 0;
}

static void append_cp(Buf *b, uint32_t cp) {
    char enc[4];
    int n = utf8_encode(cp, enc);
    buf_append(b, enc, (size_t)n);
}

Token *lex_source(Arena *arena, const char *src, size_t src_len,
                  size_t *out_count, Error *err) {
    Lexer lx;
    memset(&lx, 0, sizeof(lx));
    lx.arena = arena;
    lx.src = (const unsigned char *)src;
    lx.len = src_len;
    lx.i = 0;
    lx.line = 1;
    lx.err = err;
    lx.tv.items = NULL;
    lx.tv.len = 0;
    lx.tv.cap = 0;

    if (setjmp(lx.jmp)) {
        free(lx.tv.items);
        return NULL;
    }

    if (!utf8_validate(src, src_len)) {
        lex_fail(&lx, 1, "source is not valid UTF-8");
    }

    while (lx.i < lx.len) {
        uint32_t cp = 0;
        int n = utf8_decode(lx.src, lx.len, lx.i, &cp);
        if (n == 0) {
            lex_fail(&lx, lx.line, "source is not valid UTF-8");
        }

        if (cp == ' ' || cp == '\t' || cp == '\r' || cp == 0xFEFF) {
            lx.i += (size_t)n;
            continue;
        }
        if (cp == '\n') {
            Token t = {T_NEWLINE, lx.line, NULL, 0};
            tv_push(&lx, t);
            lx.line += 1;
            lx.i += 1;
            continue;
        }
        if (lx.src[lx.i] == '/' && lx.i + 1 < lx.len && lx.src[lx.i + 1] == '/') {
            while (lx.i < lx.len && lx.src[lx.i] != '\n') lx.i += 1;
            continue;
        }
        if (cp == '"') {
            int start_line = lx.line;
            Buf sb;
            buf_init(&sb);
            lx.i += 1;
            bool closed = false;
            while (lx.i < lx.len) {
                uint32_t sc = 0;
                int sn = utf8_decode(lx.src, lx.len, lx.i, &sc);
                if (sc == '"') {
                    lx.i += (size_t)sn;
                    closed = true;
                    break;
                }
                if (sc == '\n') {
                    buf_free(&sb);
                    lex_fail(&lx, start_line, "unterminated string literal");
                }
                if (sc == '\\') {
                    lx.i += (size_t)sn;
                    if (lx.i >= lx.len) {
                        buf_free(&sb);
                        lex_fail(&lx, start_line, "unterminated escape sequence");
                    }
                    uint32_t ec = 0;
                    int en = utf8_decode(lx.src, lx.len, lx.i, &ec);
                    switch (ec) {
                    case 'n': buf_append_char(&sb, '\n'); lx.i += (size_t)en; break;
                    case 't': buf_append_char(&sb, '\t'); lx.i += (size_t)en; break;
                    case 'r': buf_append_char(&sb, '\r'); lx.i += (size_t)en; break;
                    case '0': buf_append_char(&sb, '\0'); lx.i += (size_t)en; break;
                    case '"': buf_append_char(&sb, '"'); lx.i += (size_t)en; break;
                    case '\\': buf_append_char(&sb, '\\'); lx.i += (size_t)en; break;
                    case 'u': {
                        lx.i += (size_t)en;
                        if (lx.i >= lx.len || lx.src[lx.i] != '{') {
                            buf_free(&sb);
                            lex_fail(&lx, start_line, "use \\u{XXXX} for Unicode escapes");
                        }
                        lx.i += 1;
                        size_t hex_start = lx.i;
                        while (lx.i < lx.len && lx.src[lx.i] != '}') lx.i += 1;
                        if (lx.i >= lx.len || lx.i == hex_start) {
                            buf_free(&sb);
                            lex_fail(&lx, start_line, "unterminated Unicode escape");
                        }
                        uint64_t value = 0;
                        bool bad_digit = false;
                        for (size_t k = hex_start; k < lx.i; k++) {
                            unsigned char c = lx.src[k];
                            unsigned hv;
                            if (c >= '0' && c <= '9') hv = (unsigned)(c - '0');
                            else if (c >= 'a' && c <= 'f') hv = (unsigned)(c - 'a' + 10);
                            else if (c >= 'A' && c <= 'F') hv = (unsigned)(c - 'A' + 10);
                            else { bad_digit = true; break; }
                            value = value * 16u + hv;
                            if (value > 0xFFFFFFFFull) { bad_digit = true; break; }
                        }
                        if (bad_digit) {
                            buf_free(&sb);
                            lex_fail(&lx, start_line, "invalid Unicode escape");
                        }
                        if (value > 0x10FFFFu || (value >= 0xD800u && value <= 0xDFFFu)) {
                            buf_free(&sb);
                            lex_fail(&lx, start_line, "invalid Unicode code point");
                        }
                        lx.i += 1; /* '}' */
                        append_cp(&sb, (uint32_t)value);
                        break;
                    }
                    default: {
                        char chbuf[4];
                        int cn = utf8_encode(ec, chbuf);
                        chbuf[cn] = '\0';
                        buf_free(&sb);
                        lex_fail(&lx, start_line, "unknown escape '\\%s'", chbuf);
                    }
                    }
                    continue;
                }
                buf_append(&sb, lx.src + lx.i, (size_t)sn);
                lx.i += (size_t)sn;
            }
            if (!closed) {
                buf_free(&sb);
                lex_fail(&lx, start_line, "unterminated string literal");
            }
            char *text = arena_strndup(arena, sb.data ? sb.data : "", sb.len);
            Token t = {T_STR, start_line, text, sb.len};
            buf_free(&sb);
            tv_push(&lx, t);
            continue;
        }
        unsigned char c = lx.src[lx.i];
        if (isdigit((unsigned char)c) ||
            (c == '.' && lx.i + 1 < lx.len && isdigit(lx.src[lx.i + 1]))) {
            size_t start = lx.i;
            if (c == '0' && lx.i + 1 < lx.len &&
                (lx.src[lx.i + 1] == 'x' || lx.src[lx.i + 1] == 'X' ||
                 lx.src[lx.i + 1] == 'b' || lx.src[lx.i + 1] == 'B' ||
                 lx.src[lx.i + 1] == 'o' || lx.src[lx.i + 1] == 'O')) {
                lx.i += 2;
                while (lx.i < lx.len &&
                       (isalnum(lx.src[lx.i]) || lx.src[lx.i] == '_')) {
                    lx.i += 1;
                }
            } else {
                while (lx.i < lx.len &&
                       (isdigit(lx.src[lx.i]) || lx.src[lx.i] == '_')) {
                    lx.i += 1;
                }
                if (lx.i < lx.len && lx.src[lx.i] == '.' &&
                    lx.i + 1 < lx.len && isdigit(lx.src[lx.i + 1])) {
                    lx.i += 1;
                    while (lx.i < lx.len && isdigit(lx.src[lx.i])) lx.i += 1;
                }
                if (lx.i < lx.len &&
                    (lx.src[lx.i] == 'e' || lx.src[lx.i] == 'E')) {
                    size_t save = lx.i;
                    lx.i += 1;
                    if (lx.i < lx.len &&
                        (lx.src[lx.i] == '+' || lx.src[lx.i] == '-')) {
                        lx.i += 1;
                    }
                    if (lx.i < lx.len && isdigit(lx.src[lx.i])) {
                        while (lx.i < lx.len && isdigit(lx.src[lx.i])) lx.i += 1;
                    } else {
                        lx.i = save;
                    }
                }
            }
            size_t raw_len = lx.i - start;
            char *text = arena_alloc(arena, raw_len + 1);
            size_t out_len = 0;
            for (size_t k = 0; k < raw_len; k++) {
                if (lx.src[start + k] != '_') text[out_len++] = (char)lx.src[start + k];
            }
            text[out_len] = '\0';
            Token t = {T_NUM, lx.line, text, out_len};
            tv_push(&lx, t);
            continue;
        }
        if (is_ident_start(cp)) {
            size_t start = lx.i;
            lx.i += (size_t)n;
            while (lx.i < lx.len) {
                uint32_t nc = 0;
                int nn = utf8_decode(lx.src, lx.len, lx.i, &nc);
                if (nn == 0 || !is_ident_continue(nc)) break;
                lx.i += (size_t)nn;
            }
            size_t ilen = lx.i - start;
            char *text = arena_strndup(arena, (const char *)lx.src + start, ilen);
            Token t = {T_IDENT, lx.line, text, ilen};
            tv_push(&lx, t);
            continue;
        }

        /* Multi-character operators first. */
        unsigned char n1 = lx.i + 1 < lx.len ? lx.src[lx.i + 1] : 0;
        TokenKind two = T_EOF;
        bool is_two = false;
        if (c == '=' && n1 == '=') { two = T_EQEQ; is_two = true; }
        else if (c == '!' && n1 == '=') { two = T_NEQ; is_two = true; }
        else if (c == '<' && n1 == '=') { two = T_LE; is_two = true; }
        else if (c == '>' && n1 == '=') { two = T_GE; is_two = true; }
        else if (c == '&' && n1 == '&') { two = T_AMPAMP; is_two = true; }
        else if (c == '|' && n1 == '|') { two = T_PIPEPIPE; is_two = true; }
        else if (c == '*' && n1 == '*') { two = T_STARSTAR; is_two = true; }
        else if (c == '<' && n1 == '<') { two = T_SHL; is_two = true; }
        else if (c == '>' && n1 == '>') { two = T_SHR; is_two = true; }
        else if (c == ':' && n1 == '=') { two = T_ASSIGN_COLON; is_two = true; }
        else if (c == '-' && n1 == '>') { two = T_ARROW; is_two = true; }
        else if (c == '<' && n1 == '-') { two = T_ASSIGN_LEFT_ARROW; is_two = true; }
        if (is_two) {
            Token t = {two, lx.line, NULL, 0};
            tv_push(&lx, t);
            lx.i += 2;
            continue;
        }
        if (cp == 0x2190) { /* ← */
            Token t = {T_ASSIGN_BACK_ARROW, lx.line, NULL, 0};
            tv_push(&lx, t);
            lx.i += (size_t)n;
            continue;
        }

        TokenKind one;
        switch (c) {
        case ';': one = T_SEMI; break;
        case ',': one = T_COMMA; break;
        case ':': one = T_COLON; break;
        case '(': one = T_LPAREN; break;
        case ')': one = T_RPAREN; break;
        case '[': one = T_LBRACKET; break;
        case ']': one = T_RBRACKET; break;
        case '{': one = T_LBRACE; break;
        case '}': one = T_RBRACE; break;
        case '+': one = T_PLUS; break;
        case '-': one = T_MINUS; break;
        case '*': one = T_STAR; break;
        case '/': one = T_SLASH; break;
        case '%': one = T_PERCENT; break;
        case '^': one = T_CARET; break;
        case '&': one = T_AMP; break;
        case '|': one = T_PIPE; break;
        case '~': one = T_TILDE; break;
        case '!': one = T_BANG; break;
        case '<': one = T_LT; break;
        case '>': one = T_GT; break;
        case '=': one = T_ASSIGN; break;
        case '?': one = T_QUESTION; break;
        default: {
            char chbuf[4];
            int cn = utf8_encode(cp, chbuf);
            chbuf[cn] = '\0';
            lex_fail(&lx, lx.line, "unexpected character '%s'", chbuf);
        }
        }
        Token t = {one, lx.line, NULL, 0};
        tv_push(&lx, t);
        lx.i += 1;
    }

    Token eof = {T_EOF, lx.line, NULL, 0};
    tv_push(&lx, eof);
    Token *out = arena_alloc(arena, lx.tv.len * sizeof(Token));
    memcpy(out, lx.tv.items, lx.tv.len * sizeof(Token));
    *out_count = lx.tv.len;
    free(lx.tv.items);
    return out;
}
