/* A small reader for the JSON Character.AI sends: nothing is allocated, values are pointers into the text. */
#include <stddef.h>
const char *js_get(const char *object, const char *key);   /* the value of a key, or NULL */
const char *js_first(const char *array);                   /* first element, or NULL */
const char *js_next(const char *element);                  /* following element, or NULL */
int js_string(const char *value, char *out, size_t cap);   /* decoded UTF-8, cut to fit; 0 if not a string */
int js_true(const char *value);
/* text -> the inside of a JSON string; 0 if it does not fit */
int js_escape(const char *text, char *out, size_t cap);
/* keeps what the pad's fonts can draw (ASCII and Latin-1), in place */
void js_plain(char *text);
