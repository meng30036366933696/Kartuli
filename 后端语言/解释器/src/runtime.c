/* Evaluator, lexical environments, function calls, values and formatting.
 * Runtime errors are reported through rt_error(), which formats a line-tagged
 * diagnostic and longjmps back to runtime_execute(); the CLI and REPL never
 * terminate on a language error. */
#include "kartuli.h"

#include <ctype.h>
#include <errno.h>
#include <inttypes.h>
#include <limits.h>
#include <math.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <wctype.h>

void rt_error(Runtime *rt, int line, const char *fmt, ...) {
    va_list ap;
    rt->failed = true;
    rt->err.line = line;
    rt->err.incomplete = false;
    va_start(ap, fmt);
    vsnprintf(rt->err.message, sizeof(rt->err.message), fmt, ap);
    va_end(ap);
    longjmp(rt->error_jmp, 1);
}

void rt_tick(Runtime *rt, int line) {
    rt->steps += 1;
    if (rt->steps > rt->max_steps) {
        rt_error(rt, line, "execution step limit exceeded");
    }
}

const char *type_name(const Value *v) {
    switch (v->type) {
    case V_NIL: return "nil";
    case V_BOOL: return "bool";
    case V_NUM: return "num";
    case V_INT: return "int";
    case V_STR: return "str";
    case V_LIST: return "list";
    case V_BUILTIN:
    case V_FUNC:
    case V_OVERLOAD: return "fn";
    case V_PTR: return "ptr";
    }
    return "unknown";
}

static const char *op_name(BinOp op) {
    switch (op) {
    case B_ADD: return "+";
    case B_SUB: return "-";
    case B_MUL: return "*";
    case B_DIV: return "/";
    case B_MOD: return "%";
    case B_POW: return "**";
    case B_EQ: return "==";
    case B_NE: return "!=";
    case B_LT: return "<";
    case B_LE: return "<=";
    case B_GT: return ">";
    case B_GE: return ">=";
    case B_AND: return "and";
    case B_OR: return "or";
    case B_BITAND: return "&";
    case B_BITOR: return "|";
    case B_BITXOR: return "^";
    case B_SHL: return "<<";
    case B_SHR: return ">>";
    }
    return "?";
}

static void format_num(Buf *out, double n) {
    if (isnan(n)) {
        buf_append_cstr(out, "NaN");
        return;
    }
    if (isinf(n)) {
        buf_append_cstr(out, n > 0 ? "inf" : "-inf");
        return;
    }
    if (n == 0.0) {
        buf_append_cstr(out, "0");
        return;
    }
    if (trunc(n) == n && fabs(n) < 1e15) {
        char b[64];
        snprintf(b, sizeof(b), "%lld", (long long)n);
        buf_append_cstr(out, b);
        return;
    }
    char b[512];
    int k = snprintf(b, sizeof(b), "%.10f", n);
    if (k < 0) return;
    if ((size_t)k >= sizeof(b)) {
        /* Extremely large values: let the C library allocate the full text. */
        int need = snprintf(NULL, 0, "%.10f", n);
        if (need > 0) {
            char *big = malloc((size_t)need + 1);
            if (big) {
                snprintf(big, (size_t)need + 1, "%.10f", n);
                buf_append(out, big, (size_t)need);
                free(big);
                return;
            }
        }
        return;
    }
    size_t len = (size_t)k;
    while (len > 0 && b[len - 1] == '0') len -= 1;
    if (len > 0 && b[len - 1] == '.') len -= 1;
    buf_append(out, b, len);
}

void value_format(Runtime *rt, Value v, Buf *out, size_t depth) {
    if (depth > 40) {
        buf_append_cstr(out, "...");
        return;
    }
    switch (v.type) {
    case V_NIL:
        buf_append_cstr(out, "არაფერი");
        break;
    case V_BOOL:
        buf_append_cstr(out, v.as.boolean ? "ჭეშმარიტი" : "მცდარი");
        break;
    case V_NUM:
        format_num(out, v.as.num);
        break;
    case V_INT: {
        char b[32];
        snprintf(b, sizeof(b), "%" PRId64, v.as.integer);
        buf_append_cstr(out, b);
        break;
    }
    case V_STR:
        buf_append(out, v.as.str->data, v.as.str->len);
        break;
    case V_LIST:
        buf_append_char(out, '[');
        for (size_t i = 0; i < v.as.list->len; i++) {
            if (i > 0) buf_append_cstr(out, ", ");
            value_format(rt, v.as.list->items[i], out, depth + 1);
        }
        buf_append_char(out, ']');
        break;
    case V_BUILTIN:
        buf_append_cstr(out, "<builtin ");
        buf_append_cstr(out, builtin_name(v.as.builtin));
        buf_append_char(out, '>');
        break;
    case V_FUNC:
    case V_OVERLOAD:
        buf_append_cstr(out, "<function>");
        break;
    case V_PTR: {
        char b[40];
        snprintf(b, sizeof(b), "<ptr %" PRId64 ">", v.as.ptr);
        buf_append_cstr(out, b);
        break;
    }
    }
}

Str *value_to_str(Runtime *rt, Value v) {
    Buf b;
    buf_init(&b);
    value_format(rt, v, &b, 0);
    Str *s = str_new(b.data ? b.data : "", b.len);
    buf_free(&b);
    return s;
}

bool rt_truthy(const Value *v) {
    switch (v->type) {
    case V_NIL: return false;
    case V_BOOL: return v->as.boolean;
    case V_NUM: return v->as.num != 0.0;
    case V_INT: return v->as.integer != 0;
    case V_STR: return v->as.str->len != 0;
    case V_LIST: return v->as.list->len != 0;
    default: return true;
    }
}

bool rt_as_f64(Value v, double *out) {
    if (v.type == V_NUM) {
        *out = v.as.num;
        return true;
    }
    if (v.type == V_INT) {
        *out = (double)v.as.integer;
        return true;
    }
    return false;
}

bool rt_as_i64(Value v, int64_t *out) {
    if (v.type == V_INT) {
        *out = v.as.integer;
        return true;
    }
    if (v.type == V_NUM) {
        double n = v.as.num;
        if (!isfinite(n) || trunc(n) != n) return false;
        if (n >= 9223372036854775808.0) {
            *out = INT64_MAX;
        } else if (n <= -9223372036854775808.0) {
            *out = INT64_MIN;
        } else {
            *out = (int64_t)n;
        }
        return true;
    }
    return false;
}

Value rt_num_from_size(size_t n) { return value_num((double)n); }

bool rt_values_equal(Runtime *rt, Value a, Value b, size_t depth) {
    if (depth > 200) return false;
    if (a.type == V_NUM || a.type == V_INT || b.type == V_NUM ||
        b.type == V_INT) {
        double x, y;
        if (!rt_as_f64(a, &x) || !rt_as_f64(b, &y)) return false;
        return x == y;
    }
    switch (a.type) {
    case V_NIL:
        return b.type == V_NIL;
    case V_BOOL:
        return b.type == V_BOOL && a.as.boolean == b.as.boolean;
    case V_STR:
        return b.type == V_STR && a.as.str->len == b.as.str->len &&
               memcmp(a.as.str->data, b.as.str->data, a.as.str->len) == 0;
    case V_LIST:
        if (b.type != V_LIST) return false;
        if (a.as.list == b.as.list) return true;
        if (a.as.list->len != b.as.list->len) return false;
        for (size_t i = 0; i < a.as.list->len; i++) {
            if (!rt_values_equal(rt, a.as.list->items[i], b.as.list->items[i],
                                 depth + 1))
                return false;
        }
        return true;
    default:
        return false;
    }
}

int rt_value_order(Value a, Value b, bool *comparable) {
    *comparable = true;
    if (a.type == V_STR && b.type == V_STR) {
        size_t min = a.as.str->len < b.as.str->len ? a.as.str->len : b.as.str->len;
        int c = memcmp(a.as.str->data, b.as.str->data, min);
        if (c < 0) return -1;
        if (c > 0) return 1;
        if (a.as.str->len < b.as.str->len) return -1;
        if (a.as.str->len > b.as.str->len) return 1;
        return 0;
    }
    if (a.type == V_BOOL && b.type == V_BOOL) {
        if (a.as.boolean == b.as.boolean) return 0;
        return a.as.boolean ? 1 : -1;
    }
    double x, y;
    if (rt_as_f64(a, &x) && rt_as_f64(b, &y)) {
        if (isnan(x) || isnan(y)) {
            *comparable = false;
            return 0;
        }
        if (x < y) return -1;
        if (x > y) return 1;
        return 0;
    }
    *comparable = false;
    return 0;
}

int rt_compare_values(Runtime *rt, Value a, Value b, int line) {
    bool ok;
    int c = rt_value_order(a, b, &ok);
    if (!ok) {
        rt_error(rt, line, "cannot compare %s and %s", type_name(&a), type_name(&b));
    }
    return c;
}

/* -------------------------------------------------------------------------- */
/* Numeric literals and arithmetic                                            */
/* -------------------------------------------------------------------------- */

#include "kartuli.h" /* (keeps this file self-describing) */

#if defined(__SIZEOF_INT128__)
typedef unsigned __int128 kartuli_u128;
#define HAVE_U128 1
#endif

static bool parse_int_literal(const char *t, int64_t *out) {
    const char *p = t;
    bool neg = false;
    if (*p == '-') {
        neg = true;
        p += 1;
    } else if (*p == '+') {
        p += 1;
    }
    unsigned base = 10;
    if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) {
        base = 16;
        p += 2;
    } else if (p[0] == '0' && (p[1] == 'b' || p[1] == 'B')) {
        base = 2;
        p += 2;
    } else if (p[0] == '0' && (p[1] == 'o' || p[1] == 'O')) {
        base = 8;
        p += 2;
    }
    if (*p == '\0') return false;
#ifdef HAVE_U128
    kartuli_u128 value = 0;
    const kartuli_u128 limit = (((kartuli_u128)1) << 127) - 1;
    for (; *p; p++) {
        int d;
        unsigned char c = (unsigned char)*p;
        if (c >= '0' && c <= '9') d = c - '0';
        else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
        else return false;
        if ((unsigned)d >= base) return false;
        if (value > (limit - (kartuli_u128)d) / base) return false;
        value = value * base + (kartuli_u128)d;
    }
    uint64_t low = (uint64_t)value;
    if (neg) low = (uint64_t)0 - low;
#else
    uint64_t value = 0;
    for (; *p; p++) {
        int d;
        unsigned char c = (unsigned char)*p;
        if (c >= '0' && c <= '9') d = c - '0';
        else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
        else return false;
        if ((unsigned)d >= base) return false;
        if (value > (UINT64_MAX - (uint64_t)d) / base) return false;
        value = value * base + (uint64_t)d;
    }
    uint64_t low = neg ? (uint64_t)0 - value : value;
#endif
    int64_t signed_value;
    memcpy(&signed_value, &low, sizeof(signed_value));
    *out = signed_value;
    return true;
}

Value rt_parse_number(Runtime *rt, const char *s, size_t len, int line) {
    size_t start, end;
    utf8_trim_bounds(s, len, &start, &end);
    size_t tlen = end > start ? end - start : 0;
    if (tlen == 0) rt_error(rt, line, "empty number literal");
    char *t = malloc(tlen + 1);
    if (!t) {
        fputs("Kartuli: out of memory\n", stderr);
        exit(70);
    }
    memcpy(t, s + start, tlen);
    t[tlen] = '\0';
    int64_t iv;
    if (parse_int_literal(t, &iv)) {
        free(t);
        return value_num((double)iv);
    }
    /* Rust's f64 parser does not accept the integer prefixes; reject a C
     * hex-float reading such as 0x1p2 before calling strtod. */
    const char *body = t;
    if (*body == '+' || *body == '-') body += 1;
    bool prefixed = (body[0] == '0' && (body[1] == 'x' || body[1] == 'X' ||
                                        body[1] == 'b' || body[1] == 'B' ||
                                        body[1] == 'o' || body[1] == 'O'));
    char *finish = NULL;
    errno = 0;
    double d = prefixed ? 0.0 : strtod(t, &finish);
    bool ok = !prefixed && finish != t && finish != NULL &&
              *finish == '\0';
    if (!ok) {
        char *shown = malloc(len + 1);
        if (shown) {
            memcpy(shown, s, len);
            shown[len] = '\0';
        }
        if (shown) rt_error(rt, line, "invalid number '%s'", shown);
        rt_error(rt, line, "invalid number '%s'", t);
    }
    free(t);
    return value_num(d);
}

static Value rt_num_arithmetic(Runtime *rt, BinOp op, double x, double y, int line) {
    double r;
    switch (op) {
    case B_ADD: r = x + y; break;
    case B_SUB: r = x - y; break;
    case B_MUL: r = x * y; break;
    case B_DIV:
        if (y == 0.0) rt_error(rt, line, "division by zero");
        r = x / y;
        break;
    case B_MOD:
        if (y == 0.0) rt_error(rt, line, "division by zero");
        r = fmod(x, y);
        break;
    case B_POW: r = pow(x, y); break;
    default: r = 0.0; break;
    }
    return value_num(r);
}

Value rt_arith(Runtime *rt, BinOp op, Value a, Value b, int line) {
    if (!(a.type == V_NUM || a.type == V_INT)) {
        rt_error(rt, line, "operator '%s' is not defined for %s", op_name(op),
                 type_name(&a));
    }
    if (a.type == V_INT && b.type == V_INT) {
        int64_t x = a.as.integer, y = b.as.integer;
        switch (op) {
        case B_ADD: return value_int((int64_t)((uint64_t)x + (uint64_t)y));
        case B_SUB: return value_int((int64_t)((uint64_t)x - (uint64_t)y));
        case B_MUL: return value_int((int64_t)((uint64_t)x * (uint64_t)y));
        case B_DIV:
            if (y == 0) rt_error(rt, line, "division by zero");
            if (x == INT64_MIN && y == -1) return value_int(INT64_MIN);
            return value_int(x / y);
        case B_MOD:
            if (y == 0) rt_error(rt, line, "division by zero");
            if (x == INT64_MIN && y == -1) return value_int(0);
            return value_int(x % y);
        case B_POW: {
            if (y < 0) rt_error(rt, line, "negative exponent for integer power");
            uint64_t base = (uint64_t)x, result = 1;
            uint64_t exp = (uint64_t)y;
            while (exp > 0) {
                if (exp & 1u) result *= base;
                base *= base;
                exp >>= 1;
            }
            return value_int((int64_t)result);
        }
        default: break;
        }
    }
    double x, y;
    if (!rt_as_f64(a, &x)) rt_error(rt, line, "left operand is not a number");
    if (!rt_as_f64(b, &y)) {
        rt_error(rt, line, "right operand of '%s' is not a number", op_name(op));
    }
    return rt_num_arithmetic(rt, op, x, y, line);
}

Value rt_add(Runtime *rt, Value a, Value b, int line) {
    if (a.type == V_STR && b.type == V_STR) {
        Buf out;
        buf_init(&out);
        buf_append(&out, a.as.str->data, a.as.str->len);
        buf_append(&out, b.as.str->data, b.as.str->len);
        Value r = value_string_buf(out.data ? out.data : "", out.len);
        buf_free(&out);
        return r;
    }
    if (a.type == V_LIST && b.type == V_LIST) {
        List *l = list_new(a.as.list->len + b.as.list->len);
        for (size_t i = 0; i < a.as.list->len; i++)
            list_push(l, value_clone(a.as.list->items[i]));
        for (size_t i = 0; i < b.as.list->len; i++)
            list_push(l, value_clone(b.as.list->items[i]));
        return value_list_take(l);
    }
    return rt_arith(rt, B_ADD, a, b, line);
}

Value rt_binary(Runtime *rt, BinOp op, Value a, Value b, int line) {
    if (op == B_EQ) return value_bool(rt_values_equal(rt, a, b, 0));
    if (op == B_NE) return value_bool(!rt_values_equal(rt, a, b, 0));
    if (op == B_LT || op == B_LE || op == B_GT || op == B_GE) {
        bool ok;
        int c = rt_value_order(a, b, &ok);
        if (!ok) {
            rt_error(rt, line, "cannot compare %s and %s with '%s'",
                     type_name(&a), type_name(&b), op_name(op));
        }
        bool r = false;
        if (op == B_LT) r = c < 0;
        else if (op == B_LE) r = c <= 0;
        else if (op == B_GT) r = c > 0;
        else r = c >= 0;
        return value_bool(r);
    }
    if (op == B_BITAND || op == B_BITOR || op == B_BITXOR || op == B_SHL ||
        op == B_SHR) {
        int64_t x, y;
        if (!rt_as_i64(a, &x) || !rt_as_i64(b, &y)) {
            rt_error(rt, line, "bitwise operator expects integer");
        }
        switch (op) {
        case B_BITAND: return value_int(x & y);
        case B_BITOR: return value_int(x | y);
        case B_BITXOR: return value_int(x ^ y);
        case B_SHL: {
            if (y < 0 || y >= 64) rt_error(rt, line, "invalid shift amount");
            return value_int((int64_t)((uint64_t)x << (unsigned)y));
        }
        case B_SHR: {
            if (y < 0 || y >= 64) rt_error(rt, line, "invalid shift amount");
            if (x >= 0) return value_int((int64_t)((uint64_t)x >> (unsigned)y));
            uint64_t inv = ~(uint64_t)x;
            uint64_t shifted = inv >> (unsigned)y;
            return value_int((int64_t)~shifted);
        }
        default: break;
        }
    }
    if (op == B_AND) return value_bool(rt_truthy(&a) && rt_truthy(&b));
    if (op == B_OR) return value_bool(rt_truthy(&a) || rt_truthy(&b));
    if (op == B_ADD) return rt_add(rt, a, b, line);
    return rt_arith(rt, op, a, b, line);
}

Value rt_unary(Runtime *rt, UnOp op, Value v, int line) {
    switch (op) {
    case U_NOT: return value_bool(!rt_truthy(&v));
    case U_NEG:
        if (v.type == V_NUM) return value_num(-v.as.num);
        if (v.type == V_INT) return value_int((int64_t)((uint64_t)0 - (uint64_t)v.as.integer));
        rt_error(rt, line, "unary '-' is not defined for %s", type_name(&v));
    case U_BITNOT: {
        int64_t n;
        if (!rt_as_i64(v, &n)) rt_error(rt, line, "'~' expects an integer");
        return value_int(~n);
    }
    }
    return value_nil();
}

/* -------------------------------------------------------------------------- */
/* Evaluation                                                                 */
/* -------------------------------------------------------------------------- */

typedef enum FlowKind {
    FLOW_NORMAL,
    FLOW_RETURN,
    FLOW_BREAK,
    FLOW_CONTINUE
} FlowKind;

typedef struct Flow {
    FlowKind kind;
    Value value;
} Flow;

static Flow flow_normal(void) {
    Flow f;
    f.kind = FLOW_NORMAL;
    f.value = value_nil();
    return f;
}

static Binding *lookup_binding(Env *env, const char *name) {
    Env *e = env;
    while (e) {
        Binding *b = env_find(e, name);
        if (b) return b;
        e = e->parent;
    }
    return NULL;
}

static Value lookup_var(Runtime *rt, Env *env, const char *name, int line) {
    Binding *b = lookup_binding(env, name);
    if (!b) rt_error(rt, line, "undefined variable '%s'", name);
    return value_clone(b->value);
}

static void assign_var(Runtime *rt, Env *env, const char *name, Value v, int line) {
    Binding *b = lookup_binding(env, name);
    if (!b) {
        value_release(v);
        rt_error(rt, line, "assignment to undefined variable '%s'", name);
    }
    if (!b->mutable_binding) {
        value_release(v);
        rt_error(rt, line, "cannot assign to immutable variable '%s'", name);
    }
    value_release(b->value);
    b->value = v;
}

Value *rt_iterable_items(Runtime *rt, Value v, size_t *out_count, int line) {
    if (v.type == V_LIST) {
        size_t n = v.as.list->len;
        Value *items = n ? malloc(n * sizeof(Value)) : NULL;
        if (n && !items) {
            fputs("Kartuli: out of memory\n", stderr);
            exit(70);
        }
        for (size_t i = 0; i < n; i++) items[i] = value_clone(v.as.list->items[i]);
        *out_count = n;
        return items;
    }
    if (v.type == V_STR) {
        size_t n = utf8_count(v.as.str->data, v.as.str->len);
        Value *items = n ? malloc(n * sizeof(Value)) : NULL;
        if (n && !items) {
            fputs("Kartuli: out of memory\n", stderr);
            exit(70);
        }
        size_t i = 0, k = 0;
        while (i < v.as.str->len) {
            uint32_t cp;
            int bytes = utf8_decode((const unsigned char *)v.as.str->data,
                                    v.as.str->len, i, &cp);
            if (bytes <= 0) bytes = 1;
            items[k++] = value_string_buf(v.as.str->data + i, (size_t)bytes);
            i += (size_t)bytes;
        }
        *out_count = n;
        return items;
    }
    rt_error(rt, line, "value of type %s is not iterable", type_name(&v));
}

static Value get_index(Runtime *rt, Value target, Value idx, int line) {
    if (target.type == V_LIST) {
        int64_t i;
        if (!rt_as_i64(idx, &i)) {
            rt_error(rt, line, "index must be an integer, got %s", type_name(&idx));
        }
        int64_t len = (int64_t)target.as.list->len;
        int64_t real = i < 0 ? len + i : i;
        if (real < 0 || real >= len) {
            rt_error(rt, line,
                     "index %" PRId64 " out of range for list of length %" PRId64,
                     i, len);
        }
        return list_get(target.as.list, (size_t)real);
    }
    if (target.type == V_STR) {
        int64_t i;
        if (!rt_as_i64(idx, &i)) {
            rt_error(rt, line, "index must be an integer, got %s", type_name(&idx));
        }
        size_t len = utf8_count(target.as.str->data, target.as.str->len);
        int64_t real = i < 0 ? (int64_t)len + i : i;
        if (real < 0 || real >= (int64_t)len) {
            rt_error(rt, line,
                     "index %" PRId64 " out of range for string of length %zu", i, len);
        }
        size_t from = utf8_offset_of_char(target.as.str->data, target.as.str->len,
                                          (size_t)real);
        size_t to = utf8_offset_of_char(target.as.str->data, target.as.str->len,
                                        (size_t)real + 1);
        return value_string_buf(target.as.str->data + from, to - from);
    }
    rt_error(rt, line, "cannot index a value of type %s", type_name(&target));
}

static void set_index(Runtime *rt, Value target, Value idx, Value new_value, int line) {
    if (target.type != V_LIST) {
        rt_error(rt, line, "cannot assign an index of a %s", type_name(&target));
    }
    int64_t i;
    if (!rt_as_i64(idx, &i)) {
        rt_error(rt, line, "index must be an integer, got %s", type_name(&idx));
    }
    List *l = target.as.list;
    int64_t len = (int64_t)l->len;
    int64_t real = i < 0 ? len + i : i;
    if (real < 0 || real >= len) {
        rt_error(rt, line,
                 "index %" PRId64 " out of range for list of length %" PRId64, i, len);
    }
    value_release(l->items[real]);
    l->items[real] = new_value;
    value_release(target);
    value_release(idx);
}

static Function *function_new(Runtime *rt, const char *name, int line,
                              const char **params, size_t nparams, Block *body,
                              Env *closure) {
    (void)rt;
    Function *f = malloc(sizeof(Function));
    if (!f) {
        fputs("Kartuli: out of memory\n", stderr);
        exit(70);
    }
    f->refs = 1;
    f->name = name;
    f->line = line;
    f->nparams = nparams;
    f->params = params;
    f->body = body;
    f->closure = closure;
    env_retain(closure);
    return f;
}

static void register_function(Runtime *rt, Stmt *stmt, Env *env) {
    const char *name = stmt->as.funcdef.name;
    Binding *b = env_find(env, name);
    if (b) {
        if (b->value.type == V_OVERLOAD) {
            Function *f = function_new(rt, name, stmt->line, stmt->as.funcdef.params,
                                       stmt->as.funcdef.nparams,
                                       stmt->as.funcdef.body, env);
            Overload *o = b->value.as.overload;
            if (o->len == o->cap) {
                size_t nc = o->cap ? o->cap * 2 : 4;
                Function **fns = realloc(o->fns, nc * sizeof(Function *));
                if (!fns) {
                    fputs("Kartuli: out of memory\n", stderr);
                    exit(70);
                }
                o->fns = fns;
                o->cap = nc;
            }
            o->fns[o->len++] = f;
            return;
        }
        if (b->value.type == V_FUNC) {
            rt_error(rt, stmt->line,
                     "'%s' is already a function value, cannot define a named function",
                     name);
        }
        rt_error(rt, stmt->line, "'%s' is already defined as a non-function", name);
    }
    Function *f = function_new(rt, name, stmt->line, stmt->as.funcdef.params,
                               stmt->as.funcdef.nparams, stmt->as.funcdef.body, env);
    Overload *o = malloc(sizeof(Overload));
    if (!o) {
        fputs("Kartuli: out of memory\n", stderr);
        exit(70);
    }
    o->refs = 1;
    o->len = 1;
    o->cap = 1;
    o->fns = malloc(sizeof(Function *));
    if (!o->fns) {
        fputs("Kartuli: out of memory\n", stderr);
        exit(70);
    }
    o->fns[0] = f;
    env_define(env, name, value_overload_take(o), false);
}

static Value eval(Runtime *rt, Expr *expr, Env *env);
static Flow exec_stmt(Runtime *rt, Stmt *stmt, Env *env);
static Flow exec_stmts(Runtime *rt, Block *block, Env *env);

static Flow exec_stmts(Runtime *rt, Block *block, Env *env) {
    if (!block) return flow_normal();
    for (size_t i = 0; i < block->count; i++) {
        rt_tick(rt, block->items[i]->line);
        Flow f = exec_stmt(rt, block->items[i], env);
        if (f.kind != FLOW_NORMAL) return f;
    }
    return flow_normal();
}

static Flow exec_stmt(Runtime *rt, Stmt *stmt, Env *env) {
    switch (stmt->kind) {
    case S_LET: {
        Value v = eval(rt, stmt->as.let.value, env);
        env_define(env, stmt->as.let.name, v, stmt->as.let.mutable_binding);
        return flow_normal();
    }
    case S_ASSIGN: {
        Expr *target = stmt->as.assign.target;
        if (target->kind == E_VAR) {
            Value v = eval(rt, stmt->as.assign.value, env);
            assign_var(rt, env, target->as.text.text, v, stmt->line);
        } else if (target->kind == E_INDEX) {
            Value container = eval(rt, target->as.index.target, env);
            Value idx = eval(rt, target->as.index.index, env);
            Value v = eval(rt, stmt->as.assign.value, env);
            set_index(rt, container, idx, v, stmt->line);
        } else {
            rt_error(rt, stmt->line, "invalid assignment target");
        }
        return flow_normal();
    }
    case S_IF: {
        Value c = eval(rt, stmt->as.if_stmt.cond, env);
        bool t = rt_truthy(&c);
        value_release(c);
        return exec_stmts(rt, t ? stmt->as.if_stmt.then_body
                                : stmt->as.if_stmt.else_body, env);
    }
    case S_WHILE: {
        for (;;) {
            rt_tick(rt, stmt->line);
            Value c = eval(rt, stmt->as.while_stmt.cond, env);
            bool t = rt_truthy(&c);
            value_release(c);
            if (!t) break;
            Flow f = exec_stmts(rt, stmt->as.while_stmt.body, env);
            if (f.kind == FLOW_NORMAL) continue;
            if (f.kind == FLOW_CONTINUE) continue;
            if (f.kind == FLOW_BREAK) break;
            return f;
        }
        return flow_normal();
    }
    case S_FOR: {
        Value iter = eval(rt, stmt->as.for_stmt.iter, env);
        size_t count = 0;
        Value *items = rt_iterable_items(rt, iter, &count, stmt->line);
        value_release(iter);
        for (size_t i = 0; i < count; i++) {
            env_define(env, stmt->as.for_stmt.name, items[i], true);
            Flow f = exec_stmts(rt, stmt->as.for_stmt.body, env);
            if (f.kind == FLOW_NORMAL || f.kind == FLOW_CONTINUE) continue;
            if (f.kind == FLOW_BREAK) {
                for (size_t k = i + 1; k < count; k++) value_release(items[k]);
                free(items);
                return flow_normal();
            }
            for (size_t k = i + 1; k < count; k++) value_release(items[k]);
            free(items);
            return f;
        }
        free(items);
        return flow_normal();
    }
    case S_FUNCDEF:
        register_function(rt, stmt, env);
        return flow_normal();
    case S_RETURN: {
        Flow f;
        f.kind = FLOW_RETURN;
        f.value = stmt->as.return_value ? eval(rt, stmt->as.return_value, env)
                                        : value_nil();
        return f;
    }
    case S_BREAK: {
        Flow f = flow_normal();
        f.kind = FLOW_BREAK;
        return f;
    }
    case S_CONTINUE: {
        Flow f = flow_normal();
        f.kind = FLOW_CONTINUE;
        return f;
    }
    case S_EXPR: {
        Value v = eval(rt, stmt->as.expr, env);
        value_release(v);
        return flow_normal();
    }
    }
    return flow_normal();
}

static Value eval(Runtime *rt, Expr *expr, Env *env) {
    rt_tick(rt, expr->line);
    switch (expr->kind) {
    case E_NUM:
        return rt_parse_number(rt, expr->as.text.text, expr->as.text.len, expr->line);
    case E_STR:
        return value_string_buf(expr->as.text.text, expr->as.text.len);
    case E_BOOL:
        return value_bool(expr->as.boolean);
    case E_NIL:
        return value_nil();
    case E_VAR:
        return lookup_var(rt, env, expr->as.text.text, expr->line);
    case E_LIST: {
        List *l = list_new(expr->as.list.count);
        for (size_t i = 0; i < expr->as.list.count; i++) {
            list_push(l, eval(rt, expr->as.list.items[i], env));
        }
        return value_list_take(l);
    }
    case E_UNARY: {
        Value v = eval(rt, expr->as.unary.inner, env);
        Value r = rt_unary(rt, expr->as.unary.op, v, expr->line);
        value_release(v);
        return r;
    }
    case E_BINARY: {
        BinOp op = expr->as.binary.op;
        if (op == B_AND) {
            Value l = eval(rt, expr->as.binary.left, env);
            bool t = rt_truthy(&l);
            value_release(l);
            if (!t) return value_bool(false);
            Value r = eval(rt, expr->as.binary.right, env);
            t = rt_truthy(&r);
            value_release(r);
            return value_bool(t);
        }
        if (op == B_OR) {
            Value l = eval(rt, expr->as.binary.left, env);
            bool t = rt_truthy(&l);
            value_release(l);
            if (t) return value_bool(true);
            Value r = eval(rt, expr->as.binary.right, env);
            t = rt_truthy(&r);
            value_release(r);
            return value_bool(t);
        }
        Value l = eval(rt, expr->as.binary.left, env);
        Value r = eval(rt, expr->as.binary.right, env);
        Value out = rt_binary(rt, op, l, r, expr->line);
        value_release(l);
        value_release(r);
        return out;
    }
    case E_CALL: {
        Value callee = eval(rt, expr->as.call.callee, env);
        size_t nargs = expr->as.call.argc;
        Value *args = nargs ? malloc(nargs * sizeof(Value)) : NULL;
        if (nargs && !args) {
            fputs("Kartuli: out of memory\n", stderr);
            exit(70);
        }
        for (size_t i = 0; i < nargs; i++) {
            args[i] = eval(rt, expr->as.call.args[i], env);
        }
        Value result = rt_call(rt, callee, args, nargs, expr->line, env);
        value_release(callee);
        for (size_t i = 0; i < nargs; i++) value_release(args[i]);
        free(args);
        return result;
    }
    case E_INDEX: {
        Value target = eval(rt, expr->as.index.target, env);
        Value idx = eval(rt, expr->as.index.index, env);
        Value result = get_index(rt, target, idx, expr->line);
        value_release(target);
        value_release(idx);
        return result;
    }
    case E_LAMBDA: {
        Function *f = function_new(rt, "<lambda>", expr->line,
                                   expr->as.lambda.params, expr->as.lambda.nparams,
                                   expr->as.lambda.body, env);
        return value_func_take(f);
    }
    }
    return value_nil();
}

/* -------------------------------------------------------------------------- */
/* Calls                                                                      */
/* -------------------------------------------------------------------------- */

static Value call_function(Runtime *rt, Function *f, Value *args, size_t nargs,
                           int line) {
    if (rt->depth >= rt->max_depth) {
        rt_error(rt, line, "maximum recursion depth exceeded");
    }
    rt->depth += 1;
    if (nargs != f->nparams) {
        rt_error(rt, line, "function '%s' expects %zu argument(s), got %zu", f->name,
                 f->nparams, nargs);
    }
    Env *local = env_new(f->closure);
    for (size_t i = 0; i < f->nparams; i++) {
        env_define(local, f->params[i], value_clone(args[i]), true);
    }
    Flow fw = exec_stmts(rt, f->body, local);
    Value result;
    if (fw.kind == FLOW_RETURN) {
        result = fw.value;
    } else if (fw.kind == FLOW_NORMAL) {
        result = value_nil();
    } else if (fw.kind == FLOW_BREAK) {
        rt_error(rt, f->line, "break outside of a loop");
    } else {
        rt_error(rt, f->line, "continue outside of a loop");
    }
    env_release(local);
    rt->depth -= 1;
    return result;
}

static Function *select_overload(Runtime *rt, Overload *o, size_t nargs, int line) {
    Function *chosen = NULL;
    for (size_t i = 0; i < o->len; i++) {
        if (o->fns[i]->nparams == nargs) chosen = o->fns[i];
    }
    if (!chosen) {
        rt_error(rt, line, "no function accepts %zu argument(s)", nargs);
    }
    return chosen;
}

Value rt_call(Runtime *rt, Value callee, Value *args, size_t nargs, int line,
              Env *env) {
    switch (callee.type) {
    case V_BUILTIN:
        return builtin_dispatch(rt, callee.as.builtin, args, nargs, line, env);
    case V_FUNC:
        return call_function(rt, callee.as.func, args, nargs, line);
    case V_OVERLOAD: {
        Function *f = select_overload(rt, callee.as.overload, nargs, line);
        return call_function(rt, f, args, nargs, line);
    }
    default:
        rt_error(rt, line, "value of type %s is not callable", type_name(&callee));
    }
}

/* -------------------------------------------------------------------------- */
/* Top-level execution                                                        */
/* -------------------------------------------------------------------------- */

static void eval_program(Runtime *rt, Program *program, Env *env) {
    for (size_t i = 0; i < program->count; i++) {
        Stmt *s = program->stmts[i];
        if (s->kind == S_FUNCDEF) register_function(rt, s, env);
    }
    for (size_t i = 0; i < program->count; i++) {
        Stmt *s = program->stmts[i];
        rt_tick(rt, s->line);
        if (s->kind == S_FUNCDEF) continue;
        if (s->kind == S_EXPR) {
            Value v = eval(rt, s->as.expr, env);
            value_release(v);
            continue;
        }
        Flow f = exec_stmt(rt, s, env);
        if (f.kind == FLOW_RETURN) {
            value_release(f.value);
            rt_error(rt, s->line, "return outside of a function");
        }
        if (f.kind == FLOW_BREAK) rt_error(rt, s->line, "break outside of a loop");
        if (f.kind == FLOW_CONTINUE)
            rt_error(rt, s->line, "continue outside of a loop");
    }
}

Runtime *runtime_new(void) {
    Runtime *rt = calloc(1, sizeof(Runtime));
    if (!rt) {
        fputs("Kartuli: out of memory\n", stderr);
        exit(70);
    }
    arena_init(&rt->arena);
    buf_init(&rt->output);
    rt->globals = env_new(NULL);
    rt->heap = NULL;
    rt->heap_cap = 0;
    rt->next_ptr = 1;
    rt->depth = 0;
    rt->steps = 0;
    rt->max_depth = 600;
    rt->max_steps = 30000000;
    rt->failed = false;
    builtins_install(rt);
    return rt;
}

void runtime_free(Runtime *rt) {
    if (!rt) return;
    if (rt->heap) {
        for (size_t i = 0; i < rt->heap_cap; i++) {
            if (rt->heap[i].used) value_release(rt->heap[i].value);
        }
        free(rt->heap);
    }
    env_release(rt->globals);
    buf_free(&rt->output);
    arena_destroy(&rt->arena);
    free(rt);
}

bool runtime_execute(Runtime *rt, Program *program) {
    rt->failed = false;
    rt->steps = 0;
    rt->depth = 0;
    if (setjmp(rt->error_jmp)) return false;
    eval_program(rt, program, rt->globals);
    return true;
}

void runtime_clear_output(Runtime *rt) {
    rt->output.len = 0;
    if (rt->output.data) rt->output.data[0] = '\0';
}
