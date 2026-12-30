#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <curl/curl.h>
#include <psp2/sysmodule.h>
#include <psp2/net/net.h>
#include <psp2/net/netctl.h>
#include <psp2/kernel/rng.h>
#include <psp2/kernel/threadmgr.h>
#include "net.h"
#include "ws.h"

#define CA_FILE "app0:cacert.pem"
#define AGENT "OldChatVita/1.0"
#define BODY_MAX (4 * 1024 * 1024)
#define IN_MAX (256 * 1024)

volatile int net_cancel;
static char token[200];

int net_start(void) {
    static char memory[1024 * 1024];
    sceSysmoduleLoadModule(SCE_SYSMODULE_NET);
    SceNetInitParam param = { memory, sizeof memory, 0 };
    sceNetInit(&param);                          /* either may already be running: curl will tell */
    sceNetCtlInit();
    return curl_global_init(CURL_GLOBAL_ALL) == CURLE_OK;
}
void net_set_token(const char *t) { snprintf(token, sizeof token, "%s", t); }

static void random_bytes(void *out, unsigned n) { sceKernelGetRandomNumber(out, n); }
void net_uuid(char out[37]) {
    unsigned char r[16];
    random_bytes(r, sizeof r);
    r[6] = (r[6] & 15) | 0x40;
    r[8] = (r[8] & 63) | 0x80;
    snprintf(out, 37, "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x", r[0], r[1], r[2], r[3],
             r[4], r[5], r[6], r[7], r[8], r[9], r[10], r[11], r[12], r[13], r[14], r[15]);
}

struct body { char *data; size_t len, cap; };
static size_t take(char *data, size_t size, size_t count, void *arg) {
    struct body *b = arg;
    size_t n = size * count;
    if (b->len + n + 1 > b->cap) {
        size_t cap = b->cap ? b->cap * 2 : 32768;
        while (cap < b->len + n + 1) cap *= 2;
        if (cap > BODY_MAX) return 0;
        char *more = realloc(b->data, cap);
        if (!more) return 0;
        b->data = more;
        b->cap = cap;
    }
    memcpy(b->data + b->len, data, n);
    b->len += n;
    b->data[b->len] = 0;
    return n;
}
static int progress(void *arg, curl_off_t a, curl_off_t b, curl_off_t c, curl_off_t d) {
    (void)arg; (void)a; (void)b; (void)c; (void)d;
    return net_cancel;
}
static CURL *handle(const char *url) {
    CURL *c = curl_easy_init();
    if (!c) return NULL;
    curl_easy_setopt(c, CURLOPT_URL, url);
    curl_easy_setopt(c, CURLOPT_CAINFO, CA_FILE);
    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 20L);
    curl_easy_setopt(c, CURLOPT_HTTP_VERSION, (long)CURL_HTTP_VERSION_1_1);
    curl_easy_setopt(c, CURLOPT_USERAGENT, AGENT);
    curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, progress);
    return c;
}
char *net_get(const char *url, char *error, int errorSize) {
    CURL *c = handle(url);
    if (!c) { snprintf(error, errorSize, "Out of memory."); return NULL; }
    char auth[240];
    snprintf(auth, sizeof auth, "Authorization: Token %s", token);
    struct curl_slist *headers = curl_slist_append(NULL, auth);
    struct body b = {0};
    curl_easy_setopt(c, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, take);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &b);
    curl_easy_setopt(c, CURLOPT_TIMEOUT, 60L);
    CURLcode r = curl_easy_perform(c);
    long status = 0;
    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &status);
    curl_slist_free_all(headers);
    curl_easy_cleanup(c);
    if (r == CURLE_OK && status == 200 && b.data) return b.data;
    free(b.data);
    if (r != CURLE_OK) snprintf(error, errorSize, "Network: %s (%d)", curl_easy_strerror(r), (int)r);
    else if (status == 401 || status == 403)
        snprintf(error, errorSize, "Character.AI refused the request (HTTP %ld). Check your token.", status);
    else snprintf(error, errorSize, "Character.AI answered HTTP %ld.", status);
    return NULL;
}

/* ---- the WebSocket: curl does TLS, the handshake and the frames are ours */
#define PAUSE_US 20000
#define SILENCE_MAX (60 * 1000000 / PAUSE_US)

static int send_all(CURL *c, const void *data, size_t n) {
    const char *p = data;
    for (int waited = 0; n;) {
        size_t sent = 0;
        CURLcode r = curl_easy_send(c, p, n, &sent);
        if (r == CURLE_AGAIN) {
            if (net_cancel || ++waited > SILENCE_MAX) return 0;
            sceKernelDelayThread(PAUSE_US);
            continue;
        }
        if (r != CURLE_OK) return 0;
        p += sent;
        n -= sent;
    }
    return 1;
}
static long receive(CURL *c, void *out, size_t cap) {
    for (int waited = 0;; waited++) {
        size_t got = 0;
        CURLcode r = curl_easy_recv(c, out, cap, &got);
        if (r == CURLE_OK) return got ? (long)got : -1;
        if (r != CURLE_AGAIN || net_cancel || waited > SILENCE_MAX) return -1;
        sceKernelDelayThread(PAUSE_US);
    }
}
static int frame(CURL *c, int opcode, const void *data, size_t n) {
    uint8_t *out = malloc(n + 14), mask[4];
    if (!out) return 0;
    random_bytes(mask, sizeof mask);
    size_t m = ws_encode(out, opcode, data, n, mask);
    int ok = send_all(c, out, m);
    free(out);
    return ok;
}
int net_command(const char *json, int (*handler)(const char *reply), char *error, int errorSize) {
    char *in = malloc(IN_MAX), *message = malloc(IN_MAX);
    size_t have = 0, got = 0;
    int ok = 0;
    CURL *c = handle("https://neo.character.ai/ws/");
    snprintf(error, errorSize, "Could not connect to the chat.");
    if (!c || !in || !message) goto end;
    curl_easy_setopt(c, CURLOPT_CONNECT_ONLY, 1L);
    CURLcode r = curl_easy_perform(c);
    if (r != CURLE_OK) {
        snprintf(error, errorSize, "Could not connect to the chat: %s (%d)", curl_easy_strerror(r), (int)r);
        goto end;
    }
    char hello[700];
    int n = snprintf(hello, sizeof hello,
        "GET /ws/ HTTP/1.1\r\nHost: neo.character.ai\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
        "Sec-WebSocket-Key: dmlldXhjaGF0LWNsZS0xNg==\r\nSec-WebSocket-Version: 13\r\n"
        "Origin: https://neo.character.ai\r\nUser-Agent: " AGENT "\r\n"
        "Cookie: HTTP_AUTHORIZATION=\"Token %s\"\r\n\r\n", token);
    if (!send_all(c, hello, (size_t)n)) goto end;
    char *body = NULL;
    while (!body) {
        if (have >= IN_MAX - 1) goto end;
        long k = receive(c, in + have, IN_MAX - 1 - have);
        if (k <= 0) goto end;
        have += (size_t)k;
        in[have] = 0;
        body = strstr(in, "\r\n\r\n");
    }
    if (strncmp(in, "HTTP/1.1 101", 12)) {
        snprintf(error, errorSize, "The chat refused the connection (%.12s).", in);
        goto end;
    }
    have -= (size_t)(body + 4 - in);
    memmove(in, body + 4, have);
    if (!frame(c, 1, json, strlen(json))) goto end;
    snprintf(error, errorSize, "The connection dropped before the answer ended.");
    for (;;) {
        int fin = 0, op = 0;
        size_t off = 0, len = 0;
        long used = ws_parse((const uint8_t *)in, have, &fin, &op, &off, &len);
        if (used < 0) break;
        if (used == 0) {
            if (have >= IN_MAX) break;
            long k = receive(c, in + have, IN_MAX - have);
            if (k <= 0) break;
            have += (size_t)k;
            continue;
        }
        if (op == 8) break;
        if (op == 9) frame(c, 10, in + off, len);
        if (op <= 2) {
            if (got + len + 1 > IN_MAX) break;
            memcpy(message + got, in + off, len);
            got += len;
        }
        have -= (size_t)used;
        memmove(in, in + used, have);
        if (op <= 2 && fin) {
            message[got] = 0;
            got = 0;
            int h = handler(message);
            if (h > 0) { ok = 1; break; }
            if (h < 0) break;
        }
    }
end:
    if (c) curl_easy_cleanup(c);
    free(in);
    free(message);
    return ok;
}
