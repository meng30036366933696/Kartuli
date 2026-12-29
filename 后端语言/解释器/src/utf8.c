/* Strict UTF-8 decoding/encoding helpers.  Source files, string literals and
 * files read at runtime are valid UTF-8; these helpers never rely on a
 * particular locale for decoding or counting code points. */
#include "kartuli.h"

#include <wctype.h>

int utf8_decode(const unsigned char *s, size_t len, size_t i, uint32_t *cp) {
    if (i >= len) return 0;
    unsigned char b0 = s[i];
    if (b0 < 0x80) {
        *cp = b0;
        return 1;
    }
    if (b0 >= 0xC2 && b0 <= 0xDF) {
        if (i + 1 >= len) return 0;
        unsigned char b1 = s[i + 1];
        if ((b1 & 0xC0) != 0x80) return 0;
        *cp = ((uint32_t)(b0 & 0x1F) << 6) | (uint32_t)(b1 & 0x3F);
        return 2;
    }
    if (b0 >= 0xE0 && b0 <= 0xEF) {
        if (i + 2 >= len) return 0;
        unsigned char b1 = s[i + 1], b2 = s[i + 2];
        if ((b1 & 0xC0) != 0x80 || (b2 & 0xC0) != 0x80) return 0;
        if (b0 == 0xE0 && b1 < 0xA0) return 0; /* overlong */
        if (b0 == 0xED && b1 >= 0xA0) return 0; /* UTF-16 surrogate */
        uint32_t c = ((uint32_t)(b0 & 0x0F) << 12) |
                     ((uint32_t)(b1 & 0x3F) << 6) | (uint32_t)(b2 & 0x3F);
        *cp = c;
        return 3;
    }
    if (b0 >= 0xF0 && b0 <= 0xF4) {
        if (i + 3 >= len) return 0;
        unsigned char b1 = s[i + 1], b2 = s[i + 2], b3 = s[i + 3];
        if ((b1 & 0xC0) != 0x80 || (b2 & 0xC0) != 0x80 || (b3 & 0xC0) != 0x80)
            return 0;
        if (b0 == 0xF0 && b1 < 0x90) return 0; /* overlong */
        if (b0 == 0xF4 && b1 >= 0x90) return 0; /* > U+10FFFF */
        uint32_t c = ((uint32_t)(b0 & 0x07) << 18) |
                     ((uint32_t)(b1 & 0x3F) << 12) |
                     ((uint32_t)(b2 & 0x3F) << 6) | (uint32_t)(b3 & 0x3F);
        *cp = c;
        return 4;
    }
    return 0;
}

int utf8_encode(uint32_t cp, char out[4]) {
    if (cp < 0x80) {
        out[0] = (char)cp;
        return 1;
    }
    if (cp < 0x800) {
        out[0] = (char)(0xC0 | (cp >> 6));
        out[1] = (char)(0x80 | (cp & 0x3F));
        return 2;
    }
    if (cp < 0x10000) {
        if (cp >= 0xD800 && cp <= 0xDFFF) cp = 0xFFFD;
        out[0] = (char)(0xE0 | (cp >> 12));
        out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[2] = (char)(0x80 | (cp & 0x3F));
        return 3;
    }
    if (cp <= 0x10FFFF) {
        out[0] = (char)(0xF0 | (cp >> 18));
        out[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
        out[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[3] = (char)(0x80 | (cp & 0x3F));
        return 4;
    }
    out[0] = (char)0xEF;
    out[1] = (char)0xBF;
    out[2] = (char)0xBD;
    return 3;
}

bool utf8_validate(const char *data, size_t len) {
    const unsigned char *s = (const unsigned char *)data;
    size_t i = 0;
    while (i < len) {
        uint32_t cp;
        int n = utf8_decode(s, len, i, &cp);
        if (n == 0) return false;
        i += (size_t)n;
    }
    return true;
}

size_t utf8_count(const char *data, size_t len) {
    const unsigned char *s = (const unsigned char *)data;
    size_t i = 0, count = 0;
    while (i < len) {
        uint32_t cp;
        int n = utf8_decode(s, len, i, &cp);
        if (n == 0) {
            i += 1;
        } else {
            i += (size_t)n;
        }
        count += 1;
    }
    return count;
}

size_t utf8_offset_of_char(const char *s, size_t len, size_t char_index) {
    const unsigned char *u = (const unsigned char *)s;
    size_t i = 0, count = 0;
    while (i < len) {
        if (count == char_index) return i;
        uint32_t cp;
        int n = utf8_decode(u, len, i, &cp);
        i += n > 0 ? (size_t)n : 1;
        count += 1;
    }
    return len;
}

void utf8_trim_bounds(const char *s, size_t len, size_t *start, size_t *end) {
    const unsigned char *u = (const unsigned char *)s;
    size_t i = 0, first = len, last_end = 0;
    while (i < len) {
        uint32_t cp;
        int n = utf8_decode(u, len, i, &cp);
        if (n == 0) {
            n = 1;
            cp = u[i];
        }
        bool space = cp < 0x80 ? (cp == ' ' || cp == '\t' || cp == '\n' ||
                                  cp == '\r' || cp == '\v' || cp == '\f')
                               : iswspace((wint_t)cp) != 0;
        if (!space) {
            if (first == len) first = i;
            last_end = i + (size_t)n;
        }
        i += (size_t)n;
    }
    *start = first;
    *end = last_end;
}
