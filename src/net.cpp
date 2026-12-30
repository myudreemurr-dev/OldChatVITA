#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include <curl/curl.h>
#include <psp2/sysmodule.h>
#include <psp2/net/net.h>
#include <psp2/net/netctl.h>
#include <psp2/kernel/rng.h>
#include <psp2/kernel/threadmgr.h>
#include "net.h"
extern "C" {
#include "ws.h"
}

#define CA_FILE "app0:cacert.pem"
#define AGENT "OldChatVita/1.1"
#define BODY_MAX (24 * 1024 * 1024)
#define IN_MAX (512 * 1024)

volatile int net_cancel;
static char token[200];

bool net_start() {
    static char memory[1024 * 1024];
    sceSysmoduleLoadModule(SCE_SYSMODULE_NET);
    SceNetInitParam param = { memory, sizeof memory, 0 };
    sceNetInit(&param);                          // either may already be running: curl will tell
    sceNetCtlInit();
    return curl_global_init(CURL_GLOBAL_ALL) == CURLE_OK;
}
void net_set_token(const std::string &t) { std::snprintf(token, sizeof token, "%s", t.c_str()); }

static void random_bytes(void *out, unsigned n) { sceKernelGetRandomNumber(out, n); }
std::string net_uuid() {
    unsigned char r[16];
    random_bytes(r, sizeof r);
    r[6] = (r[6] & 15) | 0x40;
    r[8] = (r[8] & 63) | 0x80;
    char out[37];
    std::snprintf(out, 37, "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x", r[0], r[1], r[2],
                  r[3], r[4], r[5], r[6], r[7], r[8], r[9], r[10], r[11], r[12], r[13], r[14], r[15]);
    return out;
}
std::string net_escape(const std::string &text) {
    std::string out;
    for (unsigned char c : text) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' ||
            c == '.' || c == '~') out += (char)c;
        else { char h[4]; std::snprintf(h, 4, "%%%02X", c); out += h; }
    }
    return out;
}

struct Transfer {
    std::string *out;
    const std::function<void(long long, long long)> *progress;
    bool cancellable;
};
static size_t take(char *data, size_t size, size_t count, void *arg) {
    Transfer *t = (Transfer *)arg;
    size_t n = size * count;
    if (t->out->size() + n > BODY_MAX) return 0;
    t->out->append(data, n);
    return n;
}
static int moving(void *arg, curl_off_t total, curl_off_t done, curl_off_t, curl_off_t) {
    Transfer *t = (Transfer *)arg;
    if (t->progress && *t->progress) (*t->progress)(done, total);
    return t->cancellable && net_cancel;
}
static CURL *handle(const std::string &url) {
    CURL *c = curl_easy_init();
    if (!c) return nullptr;
    curl_easy_setopt(c, CURLOPT_URL, url.c_str());
    curl_easy_setopt(c, CURLOPT_CAINFO, CA_FILE);
    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 20L);
    curl_easy_setopt(c, CURLOPT_HTTP_VERSION, (long)CURL_HTTP_VERSION_1_1);
    curl_easy_setopt(c, CURLOPT_USERAGENT, AGENT);
    return c;
}
static bool run(CURL *c, curl_slist *headers, std::string &out, long &status, std::string &error,
                const std::function<void(long long, long long)> *progress, bool cancellable) {
    Transfer t = { &out, progress, cancellable };
    out.clear();
    curl_easy_setopt(c, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, take);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &t);
    curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, moving);
    curl_easy_setopt(c, CURLOPT_XFERINFODATA, &t);
    curl_easy_setopt(c, CURLOPT_TIMEOUT, progress ? 600L : 60L);
    CURLcode r = curl_easy_perform(c);
    status = 0;
    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &status);
    curl_slist_free_all(headers);
    curl_easy_cleanup(c);
    if (r != CURLE_OK) {
        error = std::string("Network: ") + curl_easy_strerror(r);
        return false;
    }
    return true;
}
// what Character.AI says went wrong, if it says anything
static std::string reason(const std::string &body) {
    for (const char *key : {"\"comment\":\"", "\"error\":\"", "\"message\":\""}) {
        size_t at = body.find(key);
        if (at == std::string::npos) continue;
        at += std::strlen(key);
        size_t end = body.find('"', at);
        if (end != std::string::npos && end - at < 200) return body.substr(at, end - at);
    }
    return "";
}
static bool verdict(long status, const std::string &out, std::string &error) {
    if (status >= 200 && status < 300) return true;
    if (status == 401 || status == 403) error = "Character.AI refused the token (HTTP " + std::to_string(status) + ").";
    else error = "Unexpected answer (HTTP " + std::to_string(status) + "). " + reason(out);
    return false;
}
bool net_call(const char *method, const std::string &url, const std::string &body, std::string &out, std::string &error) {
    CURL *c = handle(url);
    if (!c) { error = "Out of memory."; return false; }
    curl_slist *headers = curl_slist_append(nullptr, (std::string("Authorization: Token ") + token).c_str());
    if (!body.empty()) {
        headers = curl_slist_append(headers, "Content-Type: application/json");
        curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE, (long)body.size());
        curl_easy_setopt(c, CURLOPT_POSTFIELDS, body.data());
    } else if (std::strcmp(method, "GET")) {
        curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE, 0L);
        curl_easy_setopt(c, CURLOPT_POSTFIELDS, "");
    }
    if (std::strcmp(method, "GET")) curl_easy_setopt(c, CURLOPT_CUSTOMREQUEST, method);
    long status;
    if (!run(c, headers, out, status, error, nullptr, true)) return false;
    return verdict(status, out, error);
}
bool net_upload(const std::string &jpeg, std::string &out, std::string &error) {
    CURL *c = handle("https://neo.character.ai/character/v1/upload_character_avatar");
    if (!c) { error = "Out of memory."; return false; }
    curl_slist *headers = curl_slist_append(nullptr, (std::string("Authorization: Token ") + token).c_str());
    curl_mime *form = curl_mime_init(c);
    curl_mimepart *part = curl_mime_addpart(form);
    curl_mime_name(part, "image");
    curl_mime_filename(part, "avatar.jpg");
    curl_mime_type(part, "image/jpeg");
    curl_mime_data(part, jpeg.data(), jpeg.size());
    curl_easy_setopt(c, CURLOPT_MIMEPOST, form);
    long status;
    bool sent = run(c, headers, out, status, error, nullptr, true);
    curl_mime_free(form);
    return sent && verdict(status, out, error);
}
bool net_public(const std::string &url, std::string &out, std::string &error,
                const std::function<void(long long, long long)> &progress) {
    CURL *c = handle(url);
    if (!c) { error = "Out of memory."; return false; }
    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(c, CURLOPT_PROTOCOLS_STR, "https");
    curl_easy_setopt(c, CURLOPT_REDIR_PROTOCOLS_STR, "https");
    long status;
    bool big = (bool)progress;
    if (!run(c, nullptr, out, status, error, big ? &progress : nullptr, big)) return false;
    if (status != 200) { error = "HTTP " + std::to_string(status); return false; }
    return true;
}

// ---- the WebSocket: curl does TLS, the handshake and the frames are ours
#define PAUSE_US 20000
#define SILENCE_MAX (60 * 1000000 / PAUSE_US)

static bool send_all(CURL *c, const void *data, size_t n) {
    const char *p = (const char *)data;
    for (int waited = 0; n;) {
        size_t sent = 0;
        CURLcode r = curl_easy_send(c, p, n, &sent);
        if (r == CURLE_AGAIN) {
            if (net_cancel || ++waited > SILENCE_MAX) return false;
            sceKernelDelayThread(PAUSE_US);
            continue;
        }
        if (r != CURLE_OK) return false;
        p += sent;
        n -= sent;
    }
    return true;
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
static bool frame(CURL *c, int opcode, const void *data, size_t n) {
    std::vector<uint8_t> out(n + 14);
    uint8_t mask[4];
    random_bytes(mask, sizeof mask);
    size_t m = ws_encode(out.data(), opcode, (const uint8_t *)data, n, mask);
    return send_all(c, out.data(), m);
}
bool net_command(const std::string &json, const std::function<int(const std::string &)> &handler, std::string &error) {
    std::vector<char> in(IN_MAX);
    std::string message;
    size_t have = 0;
    bool ok = false;
    CURL *c = handle("https://neo.character.ai/ws/");
    error = "Could not connect to the chat.";
    if (!c) return false;
    do {
        curl_easy_setopt(c, CURLOPT_CONNECT_ONLY, 1L);
        CURLcode r = curl_easy_perform(c);
        if (r != CURLE_OK) {
            error = std::string("Could not connect to the chat: ") + curl_easy_strerror(r);
            break;
        }
        std::string hello = std::string(
            "GET /ws/ HTTP/1.1\r\nHost: neo.character.ai\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
            "Sec-WebSocket-Key: dmlldXhjaGF0LWNsZS0xNg==\r\nSec-WebSocket-Version: 13\r\n"
            "Origin: https://neo.character.ai\r\nUser-Agent: " AGENT "\r\n"
            "Cookie: HTTP_AUTHORIZATION=\"Token ") + token + "\"\r\n\r\n";
        if (!send_all(c, hello.data(), hello.size())) break;
        char *body = nullptr;
        while (!body && have < IN_MAX - 1) {
            long k = receive(c, in.data() + have, IN_MAX - 1 - have);
            if (k <= 0) break;
            have += (size_t)k;
            in[have] = 0;
            body = std::strstr(in.data(), "\r\n\r\n");
        }
        if (!body) break;
        if (std::strncmp(in.data(), "HTTP/1.1 101", 12)) {
            error = "The chat refused the connection (" + std::string(in.data(), 12) + ").";
            break;
        }
        have -= (size_t)(body + 4 - in.data());
        std::memmove(in.data(), body + 4, have);
        if (!frame(c, 1, json.data(), json.size())) break;
        error = "The connection dropped before the answer ended.";
        for (;;) {
            int fin = 0, op = 0;
            size_t off = 0, len = 0;
            long used = ws_parse((const uint8_t *)in.data(), have, &fin, &op, &off, &len);
            if (used < 0) break;
            if (used == 0) {
                if (have >= IN_MAX) break;
                long k = receive(c, in.data() + have, IN_MAX - have);
                if (k <= 0) break;
                have += (size_t)k;
                continue;
            }
            if (op == 8) break;
            if (op == 9) frame(c, 10, in.data() + off, len);
            if (op <= 2) {
                if (message.size() + len > 4 * 1024 * 1024) break;
                message.append(in.data() + off, len);
            }
            have -= (size_t)used;
            std::memmove(in.data(), in.data() + used, have);
            if (op <= 2 && fin) {
                int h = handler(message);
                message.clear();
                if (h > 0) { ok = true; break; }
                if (h < 0) break;
            }
        }
    } while (false);
    curl_easy_cleanup(c);
    return ok;
}
