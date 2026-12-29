/* Small shared utilities: diagnostics, the AST arena and a dynamic byte
 * buffer.  All code here is plain C11 plus POSIX memory allocation. */
#include "kartuli.h"

#include <stdarg.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

void error_set(Error *err, int line, bool incomplete, const char *fmt, ...) {
    va_list ap;
    err->line = line;
    err->incomplete = incomplete;
    va_start(ap, fmt);
    vsnprintf(err->message, sizeof(err->message), fmt, ap);
    va_end(ap);
}

/* -------------------------------------------------------------------------- */
/* Arena                                                                      */
/* -------------------------------------------------------------------------- */

void arena_init(Arena *a) { a->head = NULL; }

void arena_destroy(Arena *a) {
    ArenaBlock *b = a->head;
    while (b) {
        ArenaBlock *next = b->next;
        free(b);
        b = next;
    }
    a->head = NULL;
}

void *arena_alloc(Arena *a, size_t size) {
    if (size == 0) size = 1;
    size_t align = _Alignof(max_align_t);
    if (size > SIZE_MAX - (align - 1)) {
        fputs("Kartuli: out of memory\n", stderr);
        exit(70);
    }
    size = (size + align - 1) & ~(align - 1);
    if (a->head && a->head->cap - a->head->used >= size) {
        void *p = a->head->data + a->head->used;
        a->head->used += size;
        memset(p, 0, size);
        return p;
    }
    size_t cap = size > 8192 ? size : 8192;
    ArenaBlock *b = malloc(sizeof(ArenaBlock) + cap);
    if (!b) {
        fputs("Kartuli: out of memory\n", stderr);
        exit(70);
    }
    b->next = a->head;
    b->used = size;
    b->cap = cap;
    a->head = b;
    memset(b->data, 0, cap);
    return b->data;
}

char *arena_strndup(Arena *a, const char *s, size_t n) {
    char *p = arena_alloc(a, n + 1);
    if (n > 0) memcpy(p, s, n);
    p[n] = '\0';
    return p;
}

char *arena_strdup(Arena *a, const char *s) {
    return arena_strndup(a, s, strlen(s));
}

/* -------------------------------------------------------------------------- */
/* Byte buffer                                                                */
/* -------------------------------------------------------------------------- */

void buf_init(Buf *b) {
    b->data = NULL;
    b->len = 0;
    b->cap = 0;
}

void buf_free(Buf *b) {
    free(b->data);
    b->data = NULL;
    b->len = 0;
    b->cap = 0;
}

void buf_reserve(Buf *b, size_t extra) {
    if (b->len + extra + 1 <= b->cap) return;
    size_t cap = b->cap ? b->cap : 64;
    while (cap < b->len + extra + 1) cap *= 2;
    char *p = realloc(b->data, cap);
    if (!p) {
        fputs("Kartuli: out of memory\n", stderr);
        exit(70);
    }
    b->data = p;
    b->cap = cap;
    b->data[b->len] = '\0';
}

void buf_append(Buf *b, const void *data, size_t len) {
    if (len == 0) {
        if (!b->data) {
            buf_reserve(b, 0);
            b->data[0] = '\0';
        }
        return;
    }
    buf_reserve(b, len);
    memcpy(b->data + b->len, data, len);
    b->len += len;
    b->data[b->len] = '\0';
}

void buf_append_cstr(Buf *b, const char *s) { buf_append(b, s, strlen(s)); }

void buf_append_char(Buf *b, char c) { buf_append(b, &c, 1); }

void buf_printf(Buf *b, const char *fmt, ...) {
    va_list ap;
    char small[256];
    va_start(ap, fmt);
    int n = vsnprintf(small, sizeof(small), fmt, ap);
    va_end(ap);
    if (n < 0) return;
    if ((size_t)n < sizeof(small)) {
        buf_append(b, small, (size_t)n);
        return;
    }
    char *big = malloc((size_t)n + 1);
    if (!big) {
        fputs("Kartuli: out of memory\n", stderr);
        exit(70);
    }
    va_start(ap, fmt);
    vsnprintf(big, (size_t)n + 1, fmt, ap);
    va_end(ap);
    buf_append(b, big, (size_t)n);
    free(big);
}
