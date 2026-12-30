#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "json.h"
int main(void) {
    const char *j = "{\"a\":{\"x\":\"}\\\"]\"},\"turns\":[{\"t\":\"h\\u00e9\\ud83d\\ude00\\n\",\"f\":true}, {\"t\":\"two\"}],\"n\":12}";
    char s[64];
    const char *e = js_first(js_get(j, "turns"));
    assert(js_string(js_get(e, "t"), s, sizeof s) && !strcmp(s, "h\xc3\xa9\xf0\x9f\x98\x80\n"));
    js_plain(s); assert(!strcmp(s, "h\xc3\xa9\n"));
    assert(js_true(js_get(e, "f")));
    e = js_next(e);
    assert(js_string(js_get(e, "t"), s, sizeof s) && !strcmp(s, "two"));
    assert(!js_next(e) && !js_get(j, "x") && js_get(j, "n"));
    assert(js_string(js_get(js_get(j, "a"), "x"), s, sizeof s) && !strcmp(s, "}\"]"));
    assert(js_string("\"ab\xc3\xa9\"", s, 4) && !strcmp(s, "ab"));
    assert(js_escape("a\"b\\\n", s, sizeof s) && !strcmp(s, "a\\\"b\\\\\\n"));
    assert(!js_escape("abcdef", s, 4));
    strcpy(s, "\xe2\x80\x99\xe2\x80\xa6"); js_plain(s); assert(!strcmp(s, "'..."));
    /* cut anywhere: must not run past the end */
    size_t n = strlen(j);
    for (size_t i = 0; i <= n; i++) {
        static char cut[512]; char *c = cut + sizeof cut - i - 1; memcpy(c, j, i); c[i] = 0;
        for (const char *t = js_first(js_get(c, "turns")); t; t = js_next(t)) js_string(js_get(t, "t"), s, sizeof s);
        js_get(c, "n");
    }
    puts("JSON OK");
    return 0;
}
