/* Reference-counted value model and lexical environments.  Numbers are
 * doubles (`num`); bitwise operators produce 64-bit `int` values; strings and
 * lists are immutable/reference-counted handles with mutable list storage. */
#include "kartuli.h"

#include <stdlib.h>
#include <string.h>

Value value_nil(void) {
    Value v;
    memset(&v, 0, sizeof(v));
    v.type = V_NIL;
    return v;
}
Value value_bool(bool b) {
    Value v = value_nil();
    v.type = V_BOOL;
    v.as.boolean = b;
    return v;
}
Value value_num(double n) {
    Value v = value_nil();
    v.type = V_NUM;
    v.as.num = n;
    return v;
}
Value value_int(int64_t n) {
    Value v = value_nil();
    v.type = V_INT;
    v.as.integer = n;
    return v;
}
Value value_builtin(int id) {
    Value v = value_nil();
    v.type = V_BUILTIN;
    v.as.builtin = id;
    return v;
}
Value value_ptr(int64_t id) {
    Value v = value_nil();
    v.type = V_PTR;
    v.as.ptr = id;
    return v;
}

Str *str_new(const char *data, size_t len) {
    Str *s = malloc(sizeof(Str) + len + 1);
    if (!s) {
        fputs("Kartuli: out of memory\n", stderr);
        exit(70);
    }
    s->refs = 1;
    s->len = len;
    if (len > 0 && data) memcpy(s->data, data, len);
    s->data[len] = '\0';
    return s;
}

void str_retain(Str *s) { s->refs += 1; }
void str_release(Str *s) {
    if (!s) return;
    s->refs -= 1;
    if (s->refs <= 0) free(s);
}

Value value_string_take(Str *s) {
    Value v = value_nil();
    v.type = V_STR;
    v.as.str = s;
    return v;
}
Value value_string_buf(const char *data, size_t len) {
    return value_string_take(str_new(data, len));
}
Value value_string_cstr(const char *s) {
    return value_string_buf(s, strlen(s));
}

List *list_new(size_t cap) {
    List *l = malloc(sizeof(List));
    if (!l) {
        fputs("Kartuli: out of memory\n", stderr);
        exit(70);
    }
    l->refs = 1;
    l->len = 0;
    l->cap = cap;
    l->items = cap ? malloc(cap * sizeof(Value)) : NULL;
    if (cap && !l->items) {
        fputs("Kartuli: out of memory\n", stderr);
        exit(70);
    }
    return l;
}

void list_retain(List *l) { l->refs += 1; }
void list_release(List *l) {
    if (!l) return;
    l->refs -= 1;
    if (l->refs > 0) return;
    for (size_t i = 0; i < l->len; i++) value_release(l->items[i]);
    free(l->items);
    free(l);
}

void list_push(List *l, Value v) {
    if (l->len == l->cap) {
        size_t nc = l->cap ? l->cap * 2 : 4;
        Value *items = realloc(l->items, nc * sizeof(Value));
        if (!items) {
            fputs("Kartuli: out of memory\n", stderr);
            exit(70);
        }
        l->items = items;
        l->cap = nc;
    }
    l->items[l->len++] = v;
}

Value list_get(List *l, size_t i) { return value_clone(l->items[i]); }
Value value_list_take(List *l) {
    Value v = value_nil();
    v.type = V_LIST;
    v.as.list = l;
    return v;
}

Value value_func_take(Function *f) {
    Value v = value_nil();
    v.type = V_FUNC;
    v.as.func = f;
    return v;
}
Value value_overload_take(Overload *o) {
    Value v = value_nil();
    v.type = V_OVERLOAD;
    v.as.overload = o;
    return v;
}

void value_retain(Value v) {
    switch (v.type) {
    case V_STR: str_retain(v.as.str); break;
    case V_LIST: list_retain(v.as.list); break;
    case V_FUNC: v.as.func->refs += 1; break;
    case V_OVERLOAD: v.as.overload->refs += 1; break;
    default: break;
    }
}

Value value_clone(Value v) {
    value_retain(v);
    return v;
}

static void function_release(Function *f) {
    if (!f) return;
    f->refs -= 1;
    if (f->refs > 0) return;
    env_release(f->closure);
    free(f);
}

static void overload_release(Overload *o) {
    if (!o) return;
    o->refs -= 1;
    if (o->refs > 0) return;
    for (size_t i = 0; i < o->len; i++) function_release(o->fns[i]);
    free(o->fns);
    free(o);
}

void value_release(Value v) {
    switch (v.type) {
    case V_STR: str_release(v.as.str); break;
    case V_LIST: list_release(v.as.list); break;
    case V_FUNC: function_release(v.as.func); break;
    case V_OVERLOAD: overload_release(v.as.overload); break;
    default: break;
    }
}

/* -------------------------------------------------------------------------- */
/* Environments                                                               */
/* -------------------------------------------------------------------------- */

static uint64_t hash_name(const char *s) {
    uint64_t h = 1469598103934665603ULL;
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        h ^= (uint64_t)*p;
        h *= 1099511628211ULL;
    }
    return h;
}

Env *env_new(Env *parent) {
    Env *e = calloc(1, sizeof(Env));
    if (!e) {
        fputs("Kartuli: out of memory\n", stderr);
        exit(70);
    }
    e->refs = 1;
    e->parent = parent;
    if (parent) env_retain(parent);
    return e;
}

void env_retain(Env *e) {
    if (e) e->refs += 1;
}

void env_release(Env *e) {
    if (!e) return;
    e->refs -= 1;
    if (e->refs > 0) return;
    Env *parent = e->parent;
    for (size_t i = 0; i < e->cap; i++) {
        if (e->slots[i].used) value_release(e->slots[i].value);
    }
    free(e->slots);
    free(e);
    env_release(parent);
}

Binding *env_find(Env *e, const char *name) {
    if (!e || e->cap == 0) return NULL;
    uint64_t h = hash_name(name);
    size_t mask = e->cap - 1;
    size_t i = (size_t)h & mask;
    for (size_t probe = 0; probe < e->cap; probe++) {
        Binding *b = &e->slots[i];
        if (!b->used) return NULL;
        if (b->hash == h && strcmp(b->name, name) == 0) return b;
        i = (i + 1) & mask;
    }
    return NULL;
}

static void env_grow(Env *e) {
    size_t nc = e->cap ? e->cap * 2 : 8;
    while (e->count * 4 >= nc * 3) nc *= 2;
    Binding *slots = calloc(nc, sizeof(Binding));
    if (!slots) {
        fputs("Kartuli: out of memory\n", stderr);
        exit(70);
    }
    size_t mask = nc - 1;
    for (size_t k = 0; k < e->cap; k++) {
        Binding *old = &e->slots[k];
        if (!old->used) continue;
        size_t i = (size_t)old->hash & mask;
        while (slots[i].used) i = (i + 1) & mask;
        slots[i] = *old;
    }
    free(e->slots);
    e->slots = slots;
    e->cap = nc;
}

void env_define(Env *e, const char *name, Value value, bool mutable_binding) {
    if (e->cap == 0 || (e->count + 1) * 4 >= e->cap * 3) env_grow(e);
    uint64_t h = hash_name(name);
    size_t mask = e->cap - 1;
    size_t i = (size_t)h & mask;
    for (;;) {
        Binding *b = &e->slots[i];
        if (!b->used) {
            b->used = true;
            b->name = name;
            b->hash = h;
            b->value = value;
            b->mutable_binding = mutable_binding;
            e->count += 1;
            return;
        }
        if (b->hash == h && strcmp(b->name, name) == 0) {
            value_release(b->value);
            b->value = value;
            b->mutable_binding = mutable_binding;
            return;
        }
        i = (i + 1) & mask;
    }
}
