#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "json.h"

static const char *space(const char *p) {
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    return p;
}
static const char *after_string(const char *p) {           /* p at the opening quote */
    for (p++; *p && *p != '"'; p++)
        if (*p == '\\' && p[1]) p++;
    return *p ? p + 1 : p;
}
static const char *after_value(const char *p) {
    p = space(p);
    if (*p == '"') return after_string(p);
    if (*p == '{' || *p == '[') {
        int depth = 0;
        while (*p) {
            if (*p == '"') { p = after_string(p); continue; }
            if (*p == '{' || *p == '[') depth++;
            if (*p == '}' || *p == ']') if (!--depth) return p + 1;
            p++;
        }
        return p;
    }
    while (*p && *p != ',' && *p != '}' && *p != ']') p++;
    return p;
}

const char *js_get(const char *object, const char *key) {
    if (!object) return NULL;
    const char *p = space(object);
    if (*p != '{') return NULL;
    size_t n = strlen(key);
    for (p = space(p + 1); *p == '"';) {
        const char *end = after_string(p);
        int same = (size_t)(end - p) == n + 2 && !memcmp(p + 1, key, n);
        p = space(end);
        if (*p != ':') return NULL;
        p = space(p + 1);
        if (same) return *p ? p : NULL;
        p = space(after_value(p));
        if (*p != ',') return NULL;
        p = space(p + 1);
    }
    return NULL;
}
const char *js_first(const char *array) {
    if (!array) return NULL;
    const char *p = space(array);
    if (*p != '[') return NULL;
    p = space(p + 1);
    return *p && *p != ']' ? p : NULL;
}
const char *js_next(const char *element) {
    if (!element) return NULL;
    const char *p = space(after_value(element));
    if (*p != ',') return NULL;
    p = space(p + 1);
    return *p ? p : NULL;
}
int js_true(const char *value) { return value && !strncmp(value, "true", 4); }

static int hex4(const char *p, unsigned *out) {
    unsigned v = 0;
    for (int i = 0; i < 4; i++) {
        char c = p[i];
        if (c >= '0' && c <= '9') v = v * 16 + (unsigned)(c - '0');
        else if ((c | 32) >= 'a' && (c | 32) <= 'f') v = v * 16 + (unsigned)((c | 32) - 'a' + 10);
        else return 0;
    }
    *out = v;
    return 1;
}
static size_t utf8(unsigned c, char *o) {
    if (c < 0x80) { o[0] = (char)c; return 1; }
    if (c < 0x800) { o[0] = (char)(0xC0 | c >> 6); o[1] = (char)(0x80 | (c & 63)); return 2; }
    if (c < 0x10000) {
        o[0] = (char)(0xE0 | c >> 12); o[1] = (char)(0x80 | (c >> 6 & 63)); o[2] = (char)(0x80 | (c & 63)); return 3;
    }
    o[0] = (char)(0xF0 | c >> 18); o[1] = (char)(0x80 | (c >> 12 & 63));
    o[2] = (char)(0x80 | (c >> 6 & 63)); o[3] = (char)(0x80 | (c & 63));
    return 4;
}
int js_string(const char *value, char *out, size_t cap) {
    if (cap) out[0] = 0;
    if (!value || !cap) return 0;
    const char *p = space(value);
    if (*p != '"') return 0;
    size_t n = 0;
    for (p++; *p && *p != '"';) {
        char one[4];
        size_t k = 1;
        if (*p == '\\' && p[1]) {
            p++;
            unsigned c, low;
            if (*p == 'u' && hex4(p + 1, &c)) {
                p += 5;
                if (c >= 0xD800 && c < 0xDC00 && p[0] == '\\' && p[1] == 'u' && hex4(p + 2, &low)) {
                    c = 0x10000 + ((c - 0xD800) << 10) + (low - 0xDC00);
                    p += 6;
                }
                k = utf8(c, one);
            } else {
                one[0] = *p == 'n' ? '\n' : *p == 't' ? ' ' : *p == 'r' ? ' ' : *p;
                p++;
            }
        } else {
            /* a whole UTF-8 sequence, so a cut never splits one */
            unsigned char c = (unsigned char)*p;
            size_t want = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
            for (k = 0; k < want && p[k]; k++) one[k] = p[k];
            p += k;
        }
        if (n + k >= cap) break;
        memcpy(out + n, one, k);
        n += k;
    }
    out[n] = 0;
    return 1;
}
int js_escape(const char *text, char *out, size_t cap) {
    size_t n = 0;
    for (; *text; text++) {
        unsigned char c = (unsigned char)*text;
        char one[8];
        if (c == '"' || c == '\\') snprintf(one, sizeof one, "\\%c", c);
        else if (c == '\n') snprintf(one, sizeof one, "\\n");
        else if (c < 32) snprintf(one, sizeof one, "\\u%04x", c);
        else { one[0] = (char)c; one[1] = 0; }
        size_t k = strlen(one);
        if (n + k >= cap) return 0;
        memcpy(out + n, one, k);
        n += k;
    }
    if (!cap) return 0;
    out[n] = 0;
    return 1;
}
void js_plain(char *text) {
    const unsigned char *p = (const unsigned char *)text;
    char *o = text;
    while (*p) {
        unsigned c = *p;
        int k = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4, have = 1;
        if (k > 1) c &= 0x3F >> (k - 1);
        while (have < k && p[have]) c = c << 6 | (p[have++] & 0x3F);
        p += have;
        if (c < 0x80) *o++ = (char)c;
        else if (c >= 0xA0 && c <= 0xFF) { *o++ = (char)(0xC0 | c >> 6); *o++ = (char)(0x80 | (c & 63)); }
        else if (c == 0x2018 || c == 0x2019) *o++ = '\'';
        else if (c == 0x201C || c == 0x201D) *o++ = '"';
        else if (c == 0x2013 || c == 0x2014) *o++ = '-';
        else if (c == 0x2026) { *o++ = '.'; *o++ = '.'; *o++ = '.'; }  /* same length in bytes */
        /* emoji and other scripts are left out */
    }
    *o = 0;
}
