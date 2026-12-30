/* OldChat for the PS Vita: an unofficial Character.AI client. Recent chats, reading a chat, sending and Continue. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <stdint.h>
#include <vita2d.h>
#include <psp2/ctrl.h>
#include <psp2/sysmodule.h>
#include <psp2/apputil.h>
#include <psp2/common_dialog.h>
#include <psp2/ime_dialog.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/power.h>
#include "json.h"
#include "net.h"

int _newlib_heap_size_user = 64 * 1024 * 1024;

#define FOLDER "ux0:data/OldChat"
#define TOKEN_FILE FOLDER "/token.txt"
#define CHATS 40
#define MESSAGES 80
#define TYPED_MAX 1000

#define W 960
#define H 544
#define TOP 56
#define BOTTOM 36
#define ROW 76
#define SCALE 1.1f
#define LINE 28
#define BUBBLE 720
#define PAD 14

#define BG      RGBA8(24, 26, 32, 255)
#define BAR     RGBA8(36, 39, 48, 255)
#define TEXT    RGBA8(238, 240, 245, 255)
#define DIM     RGBA8(150, 155, 170, 255)
#define MINE    RGBA8(38, 98, 190, 255)
#define THEIRS  RGBA8(52, 56, 68, 255)
#define SELECT  RGBA8(56, 66, 92, 255)
#define RED     RGBA8(255, 120, 110, 255)

struct chat { char id[64], character[96], name[128], preview[240]; };
struct message { int me; char *text; };
struct row { const char *start; int len, message, first, last, width, y; };

static vita2d_pgf *font;

/* ---- what is on screen */
static struct chat chats[CHATS];
static struct message messages[MESSAGES + 1];
static int chat_count, message_count, selected, list_scroll, current;
static struct row *rows;
static int row_count, row_cap, height, scroll;
static char problem[200], pending[TYPED_MAX * 3 + 1];
static enum { NO_TOKEN, LIST, CHAT } screen = NO_TOKEN;

/* ---- the worker: it fills the "new" buffers, the screen takes them once job_done is set */
static enum { JOB_NONE, JOB_CHATS, JOB_CHAT, JOB_SEND } job;
static volatile int job_done;
static int job_ok, sent_ok, new_chat_count, new_message_count;
static struct chat new_chats[CHATS], job_chat;
static struct message new_messages[MESSAGES + 1];
static char job_problem[200], job_text[TYPED_MAX * 3 + 1], account[32];
static char partial[16384];
static int partial_changed;
static SceUID lock, thread = -1;

/* ---- token */
static int token_from(const char *text) {
    char token[200];
    if (!strncmp(text, "\xef\xbb\xbf", 3)) text += 3;      /* Notepad's mark */
    while (isspace((unsigned char)*text)) text++;
    if (!strncmp(text, "Token ", 6)) text += 6;
    size_t n = 0;
    while (isalnum((unsigned char)text[n]) && n < sizeof token - 1) n++;
    if (!n || (text[n] && !isspace((unsigned char)text[n]))) return 0;
    memcpy(token, text, n);
    token[n] = 0;
    net_set_token(token);
    return 1;
}
static int load_token(void) {
    FILE *f = fopen(TOKEN_FILE, "rb");
    if (!f) return 0;
    char text[260] = {0};
    size_t n = fread(text, 1, sizeof text - 1, f);
    fclose(f);
    text[n] = 0;
    return token_from(text);
}
static int save_token(const char *text) {
    if (!token_from(text)) return 0;
    FILE *f = fopen(TOKEN_FILE, "wb");
    if (!f) return 0;
    fputs(text, f);
    fclose(f);
    return 1;
}

/* ---- loading (worker thread) */
static const char *candidate(const char *turn) {          /* the version of a message that is shown */
    char want[64], id[64];
    js_string(js_get(turn, "primary_candidate_id"), want, sizeof want);
    const char *last = NULL;
    for (const char *c = js_first(js_get(turn, "candidates")); c; c = js_next(c)) {
        js_string(js_get(c, "candidate_id"), id, sizeof id);
        if (want[0] && !strcmp(id, want)) return c;
        last = c;
    }
    return last;
}
static int fetch_chats(void) {
    if (!account[0]) {
        char *j = net_get("https://plus.character.ai/chat/user/", job_problem, sizeof job_problem);
        if (!j) return 0;
        const char *id = js_get(js_get(js_get(j, "user"), "user"), "id");
        for (int i = 0; id && id[i] >= '0' && id[i] <= '9' && i < (int)sizeof account - 1; i++)
            account[i] = id[i], account[i + 1] = 0;
        free(j);
        if (!account[0]) { snprintf(job_problem, sizeof job_problem, "Account not found: is the token right?"); return 0; }
    }
    char *j = net_get("https://neo.character.ai/chats/recent/", job_problem, sizeof job_problem);
    if (!j) return 0;
    new_chat_count = 0;
    for (const char *c = js_first(js_get(j, "chats")); c && new_chat_count < CHATS; c = js_next(c)) {
        struct chat *h = &new_chats[new_chat_count];
        memset(h, 0, sizeof *h);
        js_string(js_get(c, "chat_id"), h->id, sizeof h->id);
        js_string(js_get(c, "character_id"), h->character, sizeof h->character);
        js_string(js_get(c, "character_name"), h->name, sizeof h->name);
        const char *turn = js_first(js_get(c, "preview_turns"));
        js_string(js_get(js_first(js_get(turn, "candidates")), "raw_content"), h->preview, sizeof h->preview);
        for (char *p = h->preview; *p; p++) if (*p == '\n') *p = ' ';
        if (h->id[0]) new_chat_count++;
    }
    free(j);
    return 1;
}
static int fetch_chat(void) {
    char url[160];
    snprintf(url, sizeof url, "https://neo.character.ai/turns/%s/", job_chat.id);
    char *j = net_get(url, job_problem, sizeof job_problem);
    if (!j) return 0;
    const char *turns[MESSAGES];
    int n = 0;
    for (const char *t = js_first(js_get(j, "turns")); t && n < MESSAGES; t = js_next(t)) turns[n++] = t;
    static char text[16384];
    new_message_count = 0;
    while (n--) {                                          /* the server sends the newest first */
        js_string(js_get(candidate(turns[n]), "raw_content"), text, sizeof text);
        struct message *m = &new_messages[new_message_count];
        m->me = js_true(js_get(js_get(turns[n], "author"), "is_human"));
        m->text = strdup(text);
        if (m->text) new_message_count++;
    }
    free(j);
    return 1;
}

/* ---- sending (worker thread) */
static int on_reply(const char *json) {
    char command[48];
    js_string(js_get(json, "command"), command, sizeof command);
    if (!strcmp(command, "neo_error")) {
        char why[150];
        js_string(js_get(json, "comment"), why, sizeof why);
        snprintf(job_problem, sizeof job_problem, "Character.AI: %s", why);
        return -1;
    }
    if (!strcmp(command, "filter_user_input_self_harm")) {
        snprintf(job_problem, sizeof job_problem, "Blocked by the safety filter. If you are struggling, please talk "
                 "to someone: 988 in the US, 3114 in France.");
        return -1;
    }
    if (strcmp(command, "add_turn") && strcmp(command, "update_turn")) return 0;
    const char *turn = js_get(json, "turn");
    if (!turn || js_true(js_get(js_get(turn, "author"), "is_human"))) return 0;
    const char *c = candidate(turn);
    sceKernelLockMutex(lock, 1, NULL);
    js_string(js_get(c, "raw_content"), partial, sizeof partial);
    partial_changed = 1;
    sceKernelUnlockMutex(lock, 1);
    return js_true(js_get(c, "is_final"));
}
static int send_message(void) {
    static const char *const names[] = { "bad_memory", "boring", "ends_chat_early", "funny", "helpful", "inaccurate",
        "interesting", "long", "not_bad_memory", "not_boring", "not_ends_chat_early", "not_funny", "not_helpful",
        "not_inaccurate", "not_interesting", "not_long", "not_out_of_character", "not_repetitive", "not_short",
        "out_of_character", "repetitive", "short" };
    static char escaped[sizeof job_text * 6 + 1], notes[600], json[sizeof escaped + 1600];
    char request[37], turn[37], cand[37];
    net_uuid(request);
    net_uuid(turn);
    net_uuid(cand);
    if (!js_escape(job_text, escaped, sizeof escaped)) return 0;
    size_t n = 0;
    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++)
        n += (size_t)snprintf(notes + n, sizeof notes - n, "%s\"%s\":0", i ? "," : "", names[i]);
    if (job_text[0])
        snprintf(json, sizeof json, "{\"command\":\"create_and_generate_turn\",\"origin_id\":\"web-next\","
            "\"request_id\":\"%s\",\"payload\":{\"character_id\":\"%s\",\"num_candidates\":1,"
            "\"previous_annotations\":{%s},\"selected_language\":\"\",\"tts_enabled\":false,\"user_name\":\"\","
            "\"turn\":{\"author\":{\"author_id\":\"%s\",\"is_human\":true,\"name\":\"\"},"
            "\"candidates\":[{\"candidate_id\":\"%s\",\"raw_content\":\"%s\"}],\"primary_candidate_id\":\"%s\","
            "\"turn_key\":{\"chat_id\":\"%s\",\"turn_id\":\"%s\"}}}}",
            request, job_chat.character, notes, account, cand, escaped, cand, job_chat.id, turn);
    else
        snprintf(json, sizeof json, "{\"command\":\"generate_turn\",\"origin_id\":\"web-next\",\"request_id\":\"%s\","
            "\"payload\":{\"chat_type\":\"TYPE_ONE_ON_ONE\",\"chat_id\":\"%s\",\"character_id\":\"%s\"}}",
            request, job_chat.id, job_chat.character);
    return net_command(json, on_reply, job_problem, sizeof job_problem);
}
static int work(SceSize size, void *arg) {
    (void)size; (void)arg;
    if (job == JOB_CHATS) job_ok = fetch_chats();
    else if (job == JOB_CHAT) job_ok = fetch_chat();
    else {
        sent_ok = send_message();
        char why[sizeof job_problem];
        snprintf(why, sizeof why, "%s", sent_ok ? "" : job_problem);
        net_cancel = 0;
        job_ok = fetch_chat();                             /* the chat as the server has it now */
        if (!sent_ok) snprintf(job_problem, sizeof job_problem, "%s", why);
    }
    job_done = 1;
    return sceKernelExitDeleteThread(0);
}
static void start_job(int what) {
    if (job != JOB_NONE) return;
    job = what;
    job_done = job_ok = sent_ok = 0;
    job_problem[0] = problem[0] = partial[0] = 0;
    net_cancel = 0;
    if (current < chat_count) job_chat = chats[current];
    thread = sceKernelCreateThread("oldchat-net", work, 0x10000100, 0x40000, 0, 0, NULL);
    if (thread < 0 || sceKernelStartThread(thread, 0, NULL) < 0) {
        job = JOB_NONE;
        snprintf(problem, sizeof problem, "Could not start the network thread.");
    }
}

/* ---- text */
static int utf8_length(const char *p) {
    unsigned char c = (unsigned char)*p;
    int want = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4, n = 1;
    while (n < want && p[n]) n++;
    return n;
}
static int glyph_width(const char *p, int n) {
    static unsigned char known[0x3000];
    unsigned code = (unsigned char)*p;
    if (n == 2) code = (code & 31) << 6 | (p[1] & 63);
    else if (n == 3) code = (code & 15) << 12 | (p[1] & 63) << 6 | (p[2] & 63);
    else if (n == 4) code = 0x10000;
    if (code < 0x3000 && known[code]) return known[code] - 1;
    char one[5] = {0};
    memcpy(one, p, n);
    int w = vita2d_pgf_text_width(font, SCALE, one);
    if (code < 0x3000 && w < 255) known[code] = (unsigned char)(w + 1);
    return w;
}
/* How many bytes of p fit on a line: cuts at a space when it can. next = where the following line starts. */
static int fit(const char *p, int max, int *width, const char **next) {
    int used = 0, i = 0, space = -1, space_width = 0;
    while (p[i] && p[i] != '\n') {
        int n = utf8_length(p + i), w = glyph_width(p + i, n);
        if (used + w > max && i) {
            if (p[i] != ' ' && space > 0) { *width = space_width; *next = p + space + 1; return space; }
            *width = used;
            *next = p + i + (p[i] == ' ');
            return i;
        }
        if (p[i] == ' ') { space = i; space_width = used; }
        used += w;
        i += n;
    }
    *width = used;
    *next = p + i + (p[i] == '\n');
    return i;
}
/* one line of text, cut to a width */
static void draw_cut(int x, int y, unsigned int color, float scale, const char *text, int max) {
    char line[256];
    int width;
    const char *next;
    int n = fit(text, (int)(max * SCALE / scale), &width, &next);
    if (n > (int)sizeof line - 1) n = sizeof line - 1;
    memcpy(line, text, n);
    line[n] = 0;
    vita2d_pgf_draw_text(font, x, y, color, scale, line);
}
/* several lines; returns how many */
static int draw_wrapped(int x, int y, unsigned int color, const char *text, int max) {
    int lines = 0, width;
    for (const char *p = text; *p; lines++) {
        const char *next;
        int n = fit(p, max, &width, &next);
        char line[512];
        if (n > (int)sizeof line - 1) n = sizeof line - 1;
        memcpy(line, p, n);
        line[n] = 0;
        vita2d_pgf_draw_text(font, x, y + lines * LINE, color, SCALE, line);
        p = next;
    }
    return lines;
}

/* ---- the chat, cut into rows once */
static int bottom_scroll(void) {
    int view = H - TOP - BOTTOM;
    return height > view ? height - view : 0;
}
static void add_row(struct row r) {
    if (row_count == row_cap) {
        int cap = row_cap ? row_cap * 2 : 512;
        struct row *more = realloc(rows, cap * sizeof *rows);
        if (!more) return;
        rows = more;
        row_cap = cap;
    }
    rows[row_count++] = r;
}
static void layout(void) {
    int y = 10;
    row_count = 0;
    for (int m = 0; m < message_count; m++) {
        int first = row_count, widest = 40;
        const char *p = messages[m].text;
        do {
            struct row r = { p, 0, m, 0, 0, 0, y };
            const char *next;
            int width;
            r.len = fit(p, BUBBLE - 2 * PAD, &width, &next);
            if (width > widest) widest = width;
            add_row(r);
            y += LINE;
            p = next;
        } while (*p);
        for (int i = first; i < row_count; i++) rows[i].width = widest + 2 * PAD + 8;
        if (row_count > first) rows[first].first = rows[row_count - 1].last = 1;
        y += 26;
    }
    height = y;
}
static void free_messages(struct message *m, int *count) {
    while (*count) free(m[--*count].text);
}
static void take_messages(void) {
    free_messages(messages, &message_count);
    memcpy(messages, new_messages, new_message_count * sizeof *messages);
    message_count = new_message_count;
    new_message_count = 0;
}
static void finish_job(void) {
    int done = job;
    job = JOB_NONE;
    snprintf(problem, sizeof problem, "%s", job_problem);
    if (done == JOB_CHATS && job_ok) {
        memcpy(chats, new_chats, new_chat_count * sizeof *chats);
        chat_count = new_chat_count;
        selected = list_scroll = current = 0;
    } else if (done != JOB_CHATS) {
        if (job_ok) take_messages();
        if (done == JOB_SEND && sent_ok) pending[0] = 0;
        layout();
        scroll = bottom_scroll();
    }
    if (screen != CHAT && done != JOB_CHATS) problem[0] = 0;
}

/* ---- the keyboard */
static SceWChar16 ime_title[64], ime_initial[TYPED_MAX + 1], ime_input[TYPED_MAX + 1];
static enum { IME_NONE, IME_MESSAGE, IME_TOKEN } typing;

static void to_utf16(const char *in, SceWChar16 *out, int cap) {
    int n = 0;
    while (*in && n < cap - 2) {
        int k = utf8_length(in);
        unsigned c = (unsigned char)*in & (k == 1 ? 127 : k == 2 ? 31 : k == 3 ? 15 : 7);
        for (int i = 1; i < k; i++) c = c << 6 | (in[i] & 63);
        if (c < 0x10000) out[n++] = (SceWChar16)c;
        else {
            out[n++] = (SceWChar16)(0xD800 + ((c - 0x10000) >> 10));
            out[n++] = (SceWChar16)(0xDC00 + ((c - 0x10000) & 0x3FF));
        }
        in += k;
    }
    out[n] = 0;
}
static void to_utf8(const SceWChar16 *in, char *out, size_t cap) {
    size_t n = 0;
    while (*in && n + 5 < cap) {
        unsigned c = *in++;
        if (c >= 0xD800 && c < 0xDC00 && *in >= 0xDC00 && *in < 0xE000) c = 0x10000 + ((c - 0xD800) << 10) + (*in++ - 0xDC00);
        if (c < 0x80) out[n++] = (char)c;
        else if (c < 0x800) { out[n++] = (char)(0xC0 | c >> 6); out[n++] = (char)(0x80 | (c & 63)); }
        else if (c < 0x10000) {
            out[n++] = (char)(0xE0 | c >> 12); out[n++] = (char)(0x80 | (c >> 6 & 63)); out[n++] = (char)(0x80 | (c & 63));
        } else {
            out[n++] = (char)(0xF0 | c >> 18); out[n++] = (char)(0x80 | (c >> 12 & 63));
            out[n++] = (char)(0x80 | (c >> 6 & 63)); out[n++] = (char)(0x80 | (c & 63));
        }
    }
    out[n] = 0;
}
static void open_keyboard(int what, const char *title, const char *initial, int max) {
    to_utf16(title, ime_title, 64);
    to_utf16(initial, ime_initial, TYPED_MAX + 1);
    memset(ime_input, 0, sizeof ime_input);
    SceImeDialogParam p;
    sceImeDialogParamInit(&p);
    p.type = SCE_IME_TYPE_DEFAULT;
    p.dialogMode = SCE_IME_DIALOG_DIALOG_MODE_WITH_CANCEL;
    p.title = ime_title;
    p.maxTextLength = max;
    p.initialText = ime_initial;
    p.inputTextBuffer = ime_input;
    if (sceImeDialogInit(&p) >= 0) typing = what;
    else snprintf(problem, sizeof problem, "Could not open the keyboard.");
}
static void send_pending(const char *text) {
    if (message_count <= MESSAGES && text[0]) {           /* show it at once */
        messages[message_count].me = 1;
        messages[message_count].text = strdup(text);
        if (messages[message_count].text) message_count++;
        layout();
        scroll = bottom_scroll();
    }
    snprintf(job_text, sizeof job_text, "%s", text);
    start_job(JOB_SEND);
}
static void keyboard_closed(void) {
    SceImeDialogResult result;
    memset(&result, 0, sizeof result);
    sceImeDialogGetResult(&result);
    sceImeDialogTerm();
    int what = typing;
    typing = IME_NONE;
    if (result.button != SCE_IME_DIALOG_BUTTON_ENTER) return;
    static char text[TYPED_MAX * 3 + 1];
    to_utf8(ime_input, text, sizeof text);
    if (what == IME_TOKEN) {
        if (save_token(text)) { screen = LIST; problem[0] = 0; account[0] = 0; start_job(JOB_CHATS); }
        else snprintf(problem, sizeof problem, "That does not look like a token (letters and digits only).");
    } else if (text[0]) {
        snprintf(pending, sizeof pending, "%s", text);
        send_pending(pending);
    }
}

/* ---- input */
static void input(unsigned pressed, unsigned held, int stick) {
    if (job != JOB_NONE) {
        if (pressed & SCE_CTRL_CIRCLE) net_cancel = 1;
        if (screen != CHAT) return;
    }
    if (screen == NO_TOKEN) {
        if (pressed & SCE_CTRL_TRIANGLE) open_keyboard(IME_TOKEN, "Character.AI token", "", 190);
        if (pressed & SCE_CTRL_SQUARE) {
            if (load_token()) { screen = LIST; start_job(JOB_CHATS); }
            else snprintf(problem, sizeof problem, "Still no usable token in " TOKEN_FILE);
        }
    } else if (screen == LIST) {
        if ((pressed & SCE_CTRL_UP) && selected) selected--;
        if ((pressed & SCE_CTRL_DOWN) && selected < chat_count - 1) selected++;
        int visible = (H - TOP - BOTTOM) / ROW;
        if (selected < list_scroll) list_scroll = selected;
        if (selected >= list_scroll + visible) list_scroll = selected - visible + 1;
        if (pressed & SCE_CTRL_SQUARE) start_job(JOB_CHATS);
        if (pressed & SCE_CTRL_TRIANGLE) open_keyboard(IME_TOKEN, "New token", "", 190);
        if ((pressed & SCE_CTRL_CROSS) && selected < chat_count) {
            if (selected != current) pending[0] = 0;
            current = selected;
            screen = CHAT;
            free_messages(messages, &message_count);
            layout();
            scroll = 0;
            start_job(JOB_CHAT);
        }
    } else {
        if (held & SCE_CTRL_UP) scroll -= 9;
        if (held & SCE_CTRL_DOWN) scroll += 9;
        if (held & SCE_CTRL_LTRIGGER) scroll -= 30;
        if (held & SCE_CTRL_RTRIGGER) scroll += 30;
        scroll += stick / 8;
        if (scroll > bottom_scroll()) scroll = bottom_scroll();
        if (scroll < 0) scroll = 0;
        if (job != JOB_NONE) return;
        if (pressed & SCE_CTRL_CIRCLE) { screen = LIST; problem[0] = 0; }
        if (pressed & SCE_CTRL_TRIANGLE) open_keyboard(IME_MESSAGE, chats[current].name, pending, TYPED_MAX);
        if (pressed & SCE_CTRL_SQUARE) {
            if (message_count) send_pending("");            /* Continue */
            else start_job(JOB_CHAT);
        }
    }
}

/* ---- drawing */
static void draw_chat(void) {
    for (int i = 0; i < row_count; i++) {
        const struct row *r = &rows[i];
        int y = TOP + r->y - scroll, me = messages[r->message].me;
        if (y > H || y + LINE + 16 < TOP) continue;
        int x = me ? W - 24 - r->width : 24;
        unsigned int color = me ? MINE : THEIRS;
        int top = y - (r->first ? 8 : 0), tall = LINE + (r->first ? 8 : 0) + (r->last ? 10 : 0);
        vita2d_draw_rectangle(x, top, r->width, tall, color);
        char line[512];
        int n = r->len < (int)sizeof line - 1 ? r->len : (int)sizeof line - 1;
        memcpy(line, r->start, n);
        line[n] = 0;
        vita2d_pgf_draw_text(font, x + PAD, y + 22, TEXT, SCALE, line);
    }
    /* the answer being written: its end, over the bottom of the chat */
    if (job == JOB_SEND) {
        static char shown[sizeof partial];
        sceKernelLockMutex(lock, 1, NULL);
        if (partial_changed || !partial[0]) snprintf(shown, sizeof shown, "%s", partial);
        partial_changed = 0;
        sceKernelUnlockMutex(lock, 1);
        const char *tail[8];
        int lengths[8], n = 0, width;
        for (const char *p = shown; *p; n++) {
            const char *next;
            tail[n % 8] = p;
            lengths[n % 8] = fit(p, BUBBLE - 2 * PAD, &width, &next);
            p = next;
        }
        int count = n < 8 ? n : 8;
        int box = (count ? count : 1) * LINE + 18, y = H - BOTTOM - box - 8;
        vita2d_draw_rectangle(16, y - 6, BUBBLE + 16, box + 12, BG);
        vita2d_draw_rectangle(24, y, BUBBLE, box, THEIRS);
        if (!count) vita2d_pgf_draw_text(font, 24 + PAD, y + 29, DIM, SCALE, "Writing...");
        for (int i = 0; i < count; i++) {
            int k = (n - count + i) % 8;
            char line[512];
            int len = lengths[k] < (int)sizeof line - 1 ? lengths[k] : (int)sizeof line - 1;
            memcpy(line, tail[k], len);
            line[len] = 0;
            vita2d_pgf_draw_text(font, 24 + PAD, y + 29 + i * LINE, TEXT, SCALE, line);
        }
    }
}
static void draw(void) {
    const char *title = "OldChat", *hints = "";
    if (screen == NO_TOKEN) {
        hints = "Triangle: type the token    Square: read token.txt again";
        draw_wrapped(48, TOP + 60, TEXT, "Welcome! OldChat needs your Character.AI token.\n\n"
            "Easiest: copy it into ux0:data/OldChat/token.txt with VitaShell, then press Square.\n"
            "Or press Triangle and type it.\n\n"
            "The token gives access to your account: never share it.", W - 96);
    } else if (screen == LIST) {
        hints = "X: open    Square: refresh    Triangle: change token    Start: quit";
        if (!chat_count && job == JOB_NONE && !problem[0])
            draw_wrapped(48, TOP + 60, DIM, "No recent chats. Start one on the website or the phone app.", W - 96);
        for (int i = list_scroll; i < chat_count; i++) {
            int y = TOP + (i - list_scroll) * ROW;
            if (y >= H - BOTTOM) break;
            if (i == selected) vita2d_draw_rectangle(0, y, W, ROW, SELECT);
            draw_cut(32, y + 32, TEXT, 1.2f, chats[i].name, W - 64);
            draw_cut(32, y + 62, DIM, 1.0f, chats[i].preview, W - 64);
            vita2d_draw_rectangle(32, y + ROW - 1, W - 64, 1, BAR);
        }
    } else {
        title = chats[current].name;
        hints = job == JOB_SEND ? "Circle: stop waiting" : "Triangle: write    Square: continue    Circle: back";
        draw_chat();
    }
    vita2d_draw_rectangle(0, 0, W, TOP, BAR);
    draw_cut(24, 37, TEXT, 1.3f, title, W - 260);
    if (job != JOB_NONE) vita2d_pgf_draw_text(font, W - 180, 36, DIM, 1.0f, job == JOB_SEND ? "Writing..." : "Loading...");
    vita2d_draw_rectangle(0, H - BOTTOM, W, BOTTOM, BAR);
    vita2d_pgf_draw_text(font, 24, H - 11, DIM, 0.9f, hints);
    if (problem[0]) {
        vita2d_draw_rectangle(0, H - BOTTOM - 70, W, 70, BAR);
        draw_wrapped(24, H - BOTTOM - 42, RED, problem, W - 48);
    }
}

int main(void) {
    sceSysmoduleLoadModule(SCE_SYSMODULE_IME);
    SceAppUtilInitParam init;
    SceAppUtilBootParam boot;
    memset(&init, 0, sizeof init);
    memset(&boot, 0, sizeof boot);
    sceAppUtilInit(&init, &boot);
    SceCommonDialogConfigParam config;
    sceCommonDialogConfigParamInit(&config);
    sceCommonDialogSetConfigParam(&config);
    sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG);

    vita2d_init();
    vita2d_set_clear_color(BG);
    font = vita2d_load_default_pgf();
    lock = sceKernelCreateMutex("oldchat", 0, 0, NULL);
    sceIoMkdir("ux0:data", 0777);
    sceIoMkdir(FOLDER, 0777);

    if (!net_start()) snprintf(problem, sizeof problem, "The network could not start.");
    else if (load_token()) { screen = LIST; start_job(JOB_CHATS); }

    unsigned before = 0;
    for (;;) {
        SceCtrlData pad;
        memset(&pad, 0, sizeof pad);
        sceCtrlPeekBufferPositive(0, &pad, 1);
        unsigned pressed = pad.buttons & ~before;
        before = pad.buttons;
        if (job != JOB_NONE) {
            sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DEFAULT);    /* no sleep while waiting */
            if (job_done) finish_job();
        }
        if (typing == IME_NONE) {
            if (pressed & SCE_CTRL_START) break;
            int stick = pad.ly - 128;
            input(pressed, pad.buttons, stick > 40 || stick < -40 ? stick : 0);
        }
        vita2d_start_drawing();
        vita2d_clear_screen();
        draw();
        vita2d_end_drawing();
        vita2d_common_dialog_update();
        vita2d_swap_buffers();
        if (typing != IME_NONE && sceImeDialogGetStatus() == SCE_COMMON_DIALOG_STATUS_FINISHED) keyboard_closed();
    }
    sceKernelExitProcess(0);
    return 0;
}
