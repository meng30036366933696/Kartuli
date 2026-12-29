/* Standard library for Kartuli, implemented directly in C.  The runtime also
 * owns the explicit manual heap (new/load/store/free); it is deliberately a
 * table of opaque integer handles rather than native addresses. */
#include "kartuli.h"

#include <errno.h>
#include <inttypes.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <wctype.h>

#define KARTULI_BUILTIN_LIST(X) \
    X(BI_PRINT, "print") \
    X(BI_WRITE, "write") \
    X(BI_READFILE, "readfile") \
    X(BI_WRITEFILE, "writefile") \
    X(BI_LENGTH, "length") \
    X(BI_TYPEOF, "type_of") \
    X(BI_STR, "str") \
    X(BI_NUM, "num") \
    X(BI_ABS, "abs") \
    X(BI_MIN, "min") \
    X(BI_MAX, "max") \
    X(BI_SQRT, "sqrt") \
    X(BI_FLOOR, "floor") \
    X(BI_CEIL, "ceil") \
    X(BI_RANGE, "range") \
    X(BI_MAP, "map") \
    X(BI_FILTER, "filter") \
    X(BI_REDUCE, "reduce") \
    X(BI_PUSH, "push") \
    X(BI_POP, "pop") \
    X(BI_JOIN, "join") \
    X(BI_SPLIT, "split") \
    X(BI_UPPER, "upper") \
    X(BI_LOWER, "lower") \
    X(BI_TRIM, "trim") \
    X(BI_SUBSTRING, "substring") \
    X(BI_CONTAINS, "contains") \
    X(BI_INDEXOF, "index_of") \
    X(BI_REVERSE, "reverse") \
    X(BI_SUM, "sum") \
    X(BI_AVG, "avg") \
    X(BI_PROD, "prod") \
    X(BI_CONCAT, "concat") \
    X(BI_SIN, "sin") \
    X(BI_COS, "cos") \
    X(BI_EXP, "exp") \
    X(BI_LOG, "log") \
    X(BI_NEW, "new") \
    X(BI_LOAD, "load") \
    X(BI_STORE, "store") \
    X(BI_FREE, "free")

enum {
#define X(id, name) id,
    KARTULI_BUILTIN_LIST(X)
#undef X
    BI_COUNT
};

static const char *const BUILTIN_NAMES[] = {
#define X(id, name) name,
    KARTULI_BUILTIN_LIST(X)
#undef X
};

_Static_assert(sizeof(BUILTIN_NAMES) / sizeof(BUILTIN_NAMES[0]) == BI_COUNT,
               "builtin table mismatch");

const char *builtin_name(int id) {
    if (id < 0 || id >= BI_COUNT) return "?";
    return BUILTIN_NAMES[id];
}

static void install_builtin(Runtime *rt, const char *local, int id) {
    env_define(rt->globals, local, value_builtin(id), false);
}

void builtins_install(Runtime *rt) {
    for (int id = 0; id < BI_COUNT; id++) {
        install_builtin(rt, BUILTIN_NAMES[id], id);
    }
    /* Local (ქართული) names for the most frequently used operations. */
    install_builtin(rt, "ბეჭდვა", BI_PRINT);
    install_builtin(rt, "წაკითხვა", BI_READFILE);
    install_builtin(rt, "სიგრძე", BI_LENGTH);
    install_builtin(rt, "დიაპაზონი", BI_RANGE);
    install_builtin(rt, "ახალი", BI_NEW);
    install_builtin(rt, "ჩატვირთვა", BI_LOAD);
    install_builtin(rt, "შენახვა", BI_STORE);
    install_builtin(rt, "გათავისუფლება", BI_FREE);
}

static void need_arity(Runtime *rt, int id, size_t nargs, size_t min, size_t max,
                       int line) {
    if (nargs < min || nargs > max) {
        rt_error(rt, line, "builtin '%s' expects %zu..%zu argument(s), got %zu",
                 builtin_name(id), min, max, nargs);
    }
}

static Str *need_string(Runtime *rt, Value v, int line, const char *what) {
    if (v.type != V_STR) {
        rt_error(rt, line, "%s must be a string, got %s", what, type_name(&v));
    }
    return v.as.str;
}

static size_t find_bytes(const char *hay, size_t n, const char *needle, size_t m,
                         size_t from) {
    if (m == 0) return from <= n ? from : (size_t)-1;
    if (m > n) return (size_t)-1;
    for (size_t i = from; i + m <= n; i++) {
        if (memcmp(hay + i, needle, m) == 0) return i;
    }
    return (size_t)-1;
}

static void append_cp_buf(Buf *b, uint32_t cp) {
    char enc[4];
    int n = utf8_encode(cp, enc);
    buf_append(b, enc, (size_t)n);
}

static Str *case_map(Str *s, bool upper) {
    Buf b;
    buf_init(&b);
    size_t i = 0;
    while (i < s->len) {
        uint32_t cp;
        int n = utf8_decode((const unsigned char *)s->data, s->len, i, &cp);
        if (n == 0) {
            buf_append(&b, s->data + i, 1);
            i += 1;
            continue;
        }
        uint32_t mapped[3];
        int m = upper ? kartuli_upper(cp, mapped) : kartuli_lower(cp, mapped);
        for (int k = 0; k < m; k++) append_cp_buf(&b, mapped[k]);
        i += (size_t)n;
    }
    Str *out = str_new(b.data ? b.data : "", b.len);
    buf_free(&b);
    return out;
}

static bool str_has_nul(const Str *s) {
    return memchr(s->data, '\0', s->len) != NULL;
}

static Value read_whole_file(Runtime *rt, Str *path, int line) {
    if (str_has_nul(path)) {
        rt_error(rt, line,
                 "cannot read '%s': file name contained an unexpected NUL byte",
                 path->data);
    }
    FILE *f = fopen(path->data, "rb");
    if (!f) {
        int e = errno;
        rt_error(rt, line, "cannot read '%s': %s (os error %d)", path->data,
                 strerror(e), e);
    }
    Buf b;
    buf_init(&b);
    char chunk[8192];
    for (;;) {
        size_t n = fread(chunk, 1, sizeof(chunk), f);
        if (n > 0) buf_append(&b, chunk, n);
        if (n < sizeof(chunk)) {
            if (ferror(f)) {
                int e = errno ? errno : EIO;
                fclose(f);
                buf_free(&b);
                rt_error(rt, line, "cannot read '%s': %s (os error %d)", path->data,
                         strerror(e), e);
            }
            break;
        }
    }
    fclose(f);
    if (!utf8_validate(b.data ? b.data : "", b.len)) {
        buf_free(&b);
        rt_error(rt, line, "cannot read '%s': stream did not contain valid UTF-8",
                 path->data);
    }
    Str *s = str_new(b.data ? b.data : "", b.len);
    buf_free(&b);
    return value_string_take(s);
}

static void write_whole_file(Runtime *rt, Str *path, Str *text, int line) {
    if (str_has_nul(path)) {
        rt_error(rt, line,
                 "cannot write '%s': file name contained an unexpected NUL byte",
                 path->data);
    }
    FILE *f = fopen(path->data, "wb");
    if (!f) {
        int e = errno;
        rt_error(rt, line, "cannot write '%s': %s (os error %d)", path->data,
                 strerror(e), e);
    }
    size_t off = 0;
    while (off < text->len) {
        size_t n = fwrite(text->data + off, 1, text->len - off, f);
        if (n == 0) {
            int e = errno ? errno : EIO;
            fclose(f);
            rt_error(rt, line, "cannot write '%s': %s (os error %d)", path->data,
                     strerror(e), e);
        }
        off += n;
    }
    if (fclose(f) != 0) {
        int e = errno;
        rt_error(rt, line, "cannot write '%s': %s (os error %d)", path->data,
                 strerror(e), e);
    }
}

static void ensure_heap(Runtime *rt, int64_t id) {
    if ((size_t)id < rt->heap_cap) return;
    size_t ncap = rt->heap_cap ? rt->heap_cap : 8;
    while (ncap <= (size_t)id) ncap *= 2;
    HeapSlot *slots = realloc(rt->heap, ncap * sizeof(HeapSlot));
    if (!slots) {
        fputs("Kartuli: out of memory\n", stderr);
        exit(70);
    }
    memset(slots + rt->heap_cap, 0, (ncap - rt->heap_cap) * sizeof(HeapSlot));
    rt->heap = slots;
    rt->heap_cap = ncap;
}

static Value builtin_range(Runtime *rt, Value *args, size_t nargs, int line) {
    if (nargs == 0 || nargs > 3) {
        rt_error(rt, line, "range expects 1 to 3 arguments");
    }
    double start = 0.0, end = 0.0, step = 1.0;
    if (nargs == 1) {
        if (!rt_as_f64(args[0], &end))
            rt_error(rt, line, "range bounds must be numbers");
    } else {
        if (!rt_as_f64(args[0], &start) || !rt_as_f64(args[1], &end))
            rt_error(rt, line, "range bounds must be numbers");
    }
    if (nargs == 3 && !rt_as_f64(args[2], &step)) {
        rt_error(rt, line, "range step must be a number");
    }
    if (step == 0.0) rt_error(rt, line, "range step must not be zero");
    List *l = list_new(8);
    double cur = start;
    size_t count = 0;
    while ((step > 0.0 && cur < end) || (step < 0.0 && cur > end)) {
        list_push(l, value_num(cur));
        cur += step;
        count += 1;
        if (count > 1000000) rt_error(rt, line, "range is too large");
    }
    return value_list_take(l);
}

static Value builtin_dispatch_impl(Runtime *rt, int id, Value *args, size_t nargs,
                                   int line, Env *env) {
    const char *name = builtin_name(id);
    switch (id) {
    case BI_PRINT: {
        for (size_t i = 0; i < nargs; i++) {
            if (i > 0) buf_append_char(&rt->output, ' ');
            value_format(rt, args[i], &rt->output, 0);
        }
        buf_append_char(&rt->output, '\n');
        return value_nil();
    }
    case BI_WRITE: {
        for (size_t i = 0; i < nargs; i++) {
            value_format(rt, args[i], &rt->output, 0);
        }
        return value_nil();
    }
    case BI_READFILE: {
        need_arity(rt, id, nargs, 1, 1, line);
        Str *path = need_string(rt, args[0], line, "path");
        return read_whole_file(rt, path, line);
    }
    case BI_WRITEFILE: {
        need_arity(rt, id, nargs, 2, 2, line);
        Str *path = need_string(rt, args[0], line, "path");
        Str *text = need_string(rt, args[1], line, "text");
        write_whole_file(rt, path, text, line);
        return value_nil();
    }
    case BI_LENGTH: {
        need_arity(rt, id, nargs, 1, 1, line);
        if (args[0].type == V_LIST) return rt_num_from_size(args[0].as.list->len);
        if (args[0].type == V_STR)
            return rt_num_from_size(utf8_count(args[0].as.str->data, args[0].as.str->len));
        rt_error(rt, line, "length expects a list or string, got %s",
                 type_name(&args[0]));
    }
    case BI_TYPEOF: {
        need_arity(rt, id, nargs, 1, 1, line);
        return value_string_cstr(type_name(&args[0]));
    }
    case BI_STR: {
        need_arity(rt, id, nargs, 1, 1, line);
        return value_string_take(value_to_str(rt, args[0]));
    }
    case BI_NUM: {
        need_arity(rt, id, nargs, 1, 1, line);
        if (args[0].type == V_NUM || args[0].type == V_INT)
            return value_clone(args[0]);
        if (args[0].type == V_BOOL) return value_num(args[0].as.boolean ? 1.0 : 0.0);
        if (args[0].type == V_STR)
            return rt_parse_number(rt, args[0].as.str->data, args[0].as.str->len, line);
        rt_error(rt, line, "cannot convert %s to a number", type_name(&args[0]));
    }
    case BI_ABS: {
        need_arity(rt, id, nargs, 1, 1, line);
        if (args[0].type == V_NUM) return value_num(fabs(args[0].as.num));
        if (args[0].type == V_INT) {
            int64_t x = args[0].as.integer;
            if (x < 0) x = (int64_t)((uint64_t)0 - (uint64_t)x);
            return value_int(x);
        }
        rt_error(rt, line, "abs expects a number, got %s", type_name(&args[0]));
    }
    case BI_MIN:
    case BI_MAX: {
        if (nargs == 0) {
            rt_error(rt, line, "%s needs at least one argument", name);
        }
        Value *items = args;
        size_t count = nargs;
        if (nargs == 1 && args[0].type == V_LIST) {
            items = args[0].as.list->items;
            count = args[0].as.list->len;
        }
        if (count == 0) rt_error(rt, line, "%s of an empty list", name);
        size_t best = 0;
        for (size_t i = 1; i < count; i++) {
            bool ok;
            int c = rt_value_order(items[i], items[best], &ok);
            if (!ok) rt_error(rt, line, "%s: values are not comparable", name);
            if ((id == BI_MIN && c < 0) || (id == BI_MAX && c > 0)) best = i;
        }
        return value_clone(items[best]);
    }
    case BI_SQRT: {
        need_arity(rt, id, nargs, 1, 1, line);
        double x;
        if (!rt_as_f64(args[0], &x))
            rt_error(rt, line, "sqrt expects a number, got %s", type_name(&args[0]));
        if (x < 0.0) rt_error(rt, line, "sqrt of a negative number");
        return value_num(sqrt(x));
    }
    case BI_FLOOR:
    case BI_CEIL: {
        need_arity(rt, id, nargs, 1, 1, line);
        if (args[0].type == V_NUM) {
            return value_num(id == BI_FLOOR ? floor(args[0].as.num)
                                            : ceil(args[0].as.num));
        }
        if (args[0].type == V_INT) return value_clone(args[0]);
        rt_error(rt, line, "%s expects a number", name);
    }
    case BI_RANGE:
        return builtin_range(rt, args, nargs, line);
    case BI_MAP:
    case BI_FILTER: {
        need_arity(rt, id, nargs, 2, 2, line);
        size_t count = 0;
        Value *items = rt_iterable_items(rt, args[0], &count, line);
        List *out = list_new(count);
        for (size_t i = 0; i < count; i++) {
            Value call_args[1];
            call_args[0] = value_clone(items[i]);
            Value r = rt_call(rt, args[1], call_args, 1, line, env);
            value_release(call_args[0]);
            if (id == BI_MAP) {
                list_push(out, r);
            } else {
                bool keep = rt_truthy(&r);
                value_release(r);
                if (keep) list_push(out, value_clone(items[i]));
            }
            value_release(items[i]);
        }
        free(items);
        return value_list_take(out);
    }
    case BI_REDUCE: {
        need_arity(rt, id, nargs, 2, 3, line);
        size_t count = 0;
        Value *items = rt_iterable_items(rt, args[0], &count, line);
        Value acc;
        size_t start = 0;
        if (nargs == 3) {
            acc = value_clone(args[1]);
        } else {
            if (count == 0) {
                free(items);
                rt_error(rt, line, "reduce of an empty list without an initial value");
            }
            acc = value_clone(items[0]);
            start = 1;
        }
        Value f = args[nargs - 1];
        for (size_t i = start; i < count; i++) {
            Value call_args[2];
            call_args[0] = value_clone(acc);
            call_args[1] = value_clone(items[i]);
            Value next = rt_call(rt, f, call_args, 2, line, env);
            value_release(call_args[0]);
            value_release(call_args[1]);
            value_release(acc);
            acc = next;
            value_release(items[i]);
        }
        if (start == 1) value_release(items[0]);
        free(items);
        return acc;
    }
    case BI_PUSH: {
        need_arity(rt, id, nargs, 2, 2, line);
        if (args[0].type != V_LIST)
            rt_error(rt, line, "push expects a list, got %s", type_name(&args[0]));
        list_push(args[0].as.list, value_clone(args[1]));
        return value_nil();
    }
    case BI_POP: {
        need_arity(rt, id, nargs, 1, 1, line);
        if (args[0].type != V_LIST)
            rt_error(rt, line, "pop expects a list, got %s", type_name(&args[0]));
        List *l = args[0].as.list;
        if (l->len == 0) rt_error(rt, line, "pop from an empty list");
        l->len -= 1;
        return l->items[l->len];
    }
    case BI_JOIN: {
        need_arity(rt, id, nargs, 1, 2, line);
        Value *items = args;
        size_t count = 1;
        if (args[0].type == V_LIST) {
            items = args[0].as.list->items;
            count = args[0].as.list->len;
        }
        Str *sep = NULL;
        if (nargs == 2) sep = need_string(rt, args[1], line, "separator");
        Buf b;
        buf_init(&b);
        for (size_t i = 0; i < count; i++) {
            if (i > 0 && sep) buf_append(&b, sep->data, sep->len);
            value_format(rt, items[i], &b, 0);
        }
        Str *out = str_new(b.data ? b.data : "", b.len);
        buf_free(&b);
        return value_string_take(out);
    }
    case BI_SPLIT: {
        need_arity(rt, id, nargs, 2, 2, line);
        Str *s = need_string(rt, args[0], line, "string");
        Str *sep = need_string(rt, args[1], line, "separator");
        List *out = list_new(4);
        if (sep->len == 0) {
            size_t i = 0;
            while (i < s->len) {
                uint32_t cp;
                int n = utf8_decode((const unsigned char *)s->data, s->len, i, &cp);
                if (n == 0) n = 1;
                list_push(out, value_string_buf(s->data + i, (size_t)n));
                i += (size_t)n;
            }
        } else {
            size_t pos = 0;
            for (;;) {
                size_t idx = find_bytes(s->data, s->len, sep->data, sep->len, pos);
                if (idx == (size_t)-1) {
                    list_push(out, value_string_buf(s->data + pos, s->len - pos));
                    break;
                }
                list_push(out, value_string_buf(s->data + pos, idx - pos));
                pos = idx + sep->len;
            }
        }
        return value_list_take(out);
    }
    case BI_UPPER:
    case BI_LOWER: {
        need_arity(rt, id, nargs, 1, 1, line);
        Str *s = need_string(rt, args[0], line, "string");
        return value_string_take(case_map(s, id == BI_UPPER));
    }
    case BI_TRIM: {
        need_arity(rt, id, nargs, 1, 1, line);
        Str *s = need_string(rt, args[0], line, "string");
        size_t a, b;
        utf8_trim_bounds(s->data, s->len, &a, &b);
        return value_string_buf(s->data + a, b > a ? b - a : 0);
    }
    case BI_SUBSTRING: {
        need_arity(rt, id, nargs, 2, 3, line);
        Str *s = need_string(rt, args[0], line, "string");
        int64_t start_i, n = 0;
        if (!rt_as_i64(args[1], &start_i))
            rt_error(rt, line, "substring start must be an integer");
        size_t len = utf8_count(s->data, s->len);
        int64_t start = start_i < 0 ? (int64_t)len + start_i : start_i;
        if (start < 0) start = 0;
        if (start > (int64_t)len) start = (int64_t)len;
        int64_t end = (int64_t)len;
        if (nargs == 3) {
            if (!rt_as_i64(args[2], &n))
                rt_error(rt, line, "substring length must be an integer");
            if (n <= 0) end = start;
            else if (n >= (int64_t)len - start) end = (int64_t)len;
            else end = start + n;
        }
        size_t from = utf8_offset_of_char(s->data, s->len, (size_t)start);
        size_t to = utf8_offset_of_char(s->data, s->len, (size_t)end);
        return value_string_buf(s->data + from, to - from);
    }
    case BI_CONTAINS: {
        need_arity(rt, id, nargs, 2, 2, line);
        if (args[0].type == V_STR) {
            Str *s = args[0].as.str;
            Str *needle = need_string(rt, args[1], line, "needle");
            return value_bool(find_bytes(s->data, s->len, needle->data, needle->len, 0) !=
                              (size_t)-1);
        }
        if (args[0].type == V_LIST) {
            for (size_t i = 0; i < args[0].as.list->len; i++) {
                if (rt_values_equal(rt, args[0].as.list->items[i], args[1], 0))
                    return value_bool(true);
            }
            return value_bool(false);
        }
        rt_error(rt, line, "contains expects a string or list, got %s",
                 type_name(&args[0]));
    }
    case BI_INDEXOF: {
        need_arity(rt, id, nargs, 2, 2, line);
        if (args[0].type == V_STR) {
            Str *s = args[0].as.str;
            Str *needle = need_string(rt, args[1], line, "needle");
            if (needle->len == 0) return value_num(0);
            size_t idx = find_bytes(s->data, s->len, needle->data, needle->len, 0);
            if (idx == (size_t)-1) return value_num(-1);
            return value_num((double)utf8_count(s->data, idx));
        }
        if (args[0].type == V_LIST) {
            for (size_t i = 0; i < args[0].as.list->len; i++) {
                if (rt_values_equal(rt, args[0].as.list->items[i], args[1], 0))
                    return value_num((double)i);
            }
            return value_num(-1);
        }
        rt_error(rt, line, "index_of expects a string or list, got %s",
                 type_name(&args[0]));
    }
    case BI_REVERSE: {
        need_arity(rt, id, nargs, 1, 1, line);
        if (args[0].type == V_LIST) {
            List *src = args[0].as.list;
            List *out = list_new(src->len);
            for (size_t i = src->len; i > 0; i--)
                list_push(out, value_clone(src->items[i - 1]));
            return value_list_take(out);
        }
        if (args[0].type == V_STR) {
            Str *s = args[0].as.str;
            size_t count = utf8_count(s->data, s->len);
            size_t *offs = malloc((count + 1) * sizeof(size_t));
            if (!offs) {
                fputs("Kartuli: out of memory\n", stderr);
                exit(70);
            }
            for (size_t i = 0; i <= count; i++)
                offs[i] = utf8_offset_of_char(s->data, s->len, i);
            Buf b;
            buf_init(&b);
            for (size_t i = count; i > 0; i--)
                buf_append(&b, s->data + offs[i - 1], offs[i] - offs[i - 1]);
            free(offs);
            Str *out = str_new(b.data ? b.data : "", b.len);
            buf_free(&b);
            return value_string_take(out);
        }
        rt_error(rt, line, "reverse expects a string or list, got %s",
                 type_name(&args[0]));
    }
    case BI_SUM:
    case BI_AVG:
    case BI_PROD: {
        need_arity(rt, id, nargs, 1, 1, line);
        Value *items = args;
        size_t count = 1;
        if (args[0].type == V_LIST) {
            items = args[0].as.list->items;
            count = args[0].as.list->len;
        }
        if (id == BI_AVG && count == 0) rt_error(rt, line, "avg of an empty list");
        Value acc = value_num(id == BI_PROD ? 1.0 : 0.0);
        for (size_t i = 0; i < count; i++) {
            Value next = rt_binary(rt, id == BI_PROD ? B_MUL : B_ADD, acc, items[i], line);
            value_release(acc);
            acc = next;
        }
        if (id == BI_AVG) {
            Value divisor = rt_num_from_size(count);
            Value next = rt_arith(rt, B_DIV, acc, divisor, line);
            value_release(acc);
            acc = next;
        }
        return acc;
    }
    case BI_CONCAT: {
        need_arity(rt, id, nargs, 2, 2, line);
        if (args[0].type == V_LIST && args[1].type == V_LIST) {
            List *a = args[0].as.list, *b = args[1].as.list;
            List *out = list_new(a->len + b->len);
            for (size_t i = 0; i < a->len; i++) list_push(out, value_clone(a->items[i]));
            for (size_t i = 0; i < b->len; i++) list_push(out, value_clone(b->items[i]));
            return value_list_take(out);
        }
        if (args[0].type == V_STR && args[1].type == V_STR) {
            Str *a = args[0].as.str, *b = args[1].as.str;
            Buf out;
            buf_init(&out);
            buf_append(&out, a->data, a->len);
            buf_append(&out, b->data, b->len);
            Str *s = str_new(out.data ? out.data : "", out.len);
            buf_free(&out);
            return value_string_take(s);
        }
        rt_error(rt, line, "concat expects two lists or two strings");
    }
    case BI_SIN:
    case BI_COS:
    case BI_EXP:
    case BI_LOG: {
        need_arity(rt, id, nargs, 1, 1, line);
        double x;
        if (!rt_as_f64(args[0], &x))
            rt_error(rt, line, "%s expects a number or expression", name);
        double r;
        if (id == BI_SIN) r = sin(x);
        else if (id == BI_COS) r = cos(x);
        else if (id == BI_EXP) r = exp(x);
        else r = log(x);
        return value_num(r);
    }
    case BI_NEW: {
        need_arity(rt, id, nargs, 1, 1, line);
        int64_t ptr = rt->next_ptr;
        rt->next_ptr += 1;
        ensure_heap(rt, ptr);
        rt->heap[ptr].used = true;
        rt->heap[ptr].value = value_clone(args[0]);
        return value_ptr(ptr);
    }
    case BI_LOAD: {
        need_arity(rt, id, nargs, 1, 1, line);
        if (args[0].type != V_PTR)
            rt_error(rt, line, "load expects a pointer, got %s", type_name(&args[0]));
        int64_t ptr = args[0].as.ptr;
        if (ptr <= 0 || (size_t)ptr >= rt->heap_cap || !rt->heap[ptr].used)
            rt_error(rt, line, "invalid or freed pointer %" PRId64, ptr);
        return value_clone(rt->heap[ptr].value);
    }
    case BI_STORE: {
        need_arity(rt, id, nargs, 2, 2, line);
        if (args[0].type != V_PTR)
            rt_error(rt, line, "store expects a pointer, got %s", type_name(&args[0]));
        int64_t ptr = args[0].as.ptr;
        if (ptr <= 0 || (size_t)ptr >= rt->heap_cap || !rt->heap[ptr].used)
            rt_error(rt, line, "invalid or freed pointer %" PRId64, ptr);
        value_release(rt->heap[ptr].value);
        rt->heap[ptr].value = value_clone(args[1]);
        return value_nil();
    }
    case BI_FREE: {
        need_arity(rt, id, nargs, 1, 1, line);
        if (args[0].type != V_PTR)
            rt_error(rt, line, "free expects a pointer, got %s", type_name(&args[0]));
        int64_t ptr = args[0].as.ptr;
        if (ptr <= 0 || (size_t)ptr >= rt->heap_cap || !rt->heap[ptr].used)
            rt_error(rt, line, "invalid or already freed pointer %" PRId64, ptr);
        value_release(rt->heap[ptr].value);
        rt->heap[ptr].value = value_nil();
        rt->heap[ptr].used = false;
        return value_nil();
    }
    default:
        rt_error(rt, line, "unknown builtin '%s'", name);
    }
}

Value builtin_dispatch(Runtime *rt, int id, Value *args, size_t nargs, int line,
                       Env *env) {
    return builtin_dispatch_impl(rt, id, args, nargs, line, env);
}
