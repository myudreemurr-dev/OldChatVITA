#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <pthread.h>
#include <unordered_map>
#include <ft2build.h>
#include FT_FREETYPE_H
#include <psp2/apputil.h>
#include <psp2/common_dialog.h>
#include <psp2/ctrl.h>
#include <psp2/ime_dialog.h>
#include <psp2/io/dirent.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/power.h>
#include <psp2/sysmodule.h>
#include <psp2/touch.h>
#include "core.h"
#include "img.h"
#include "net.h"

// ---------------------------------------------------------------- theme
Theme theme;
static bool dark_now = true;
bool is_dark() { return dark_now; }
void set_dark(bool dark) {
    dark_now = dark;
    if (dark)
        theme = { (unsigned)RGBA8(18, 20, 27, 255), (unsigned)RGBA8(28, 52, 96, 255), (unsigned)RGBA8(18, 34, 66, 255), (unsigned)RGBA8(32, 36, 47, 255),
                  (unsigned)RGBA8(52, 78, 128, 255), (unsigned)RGBA8(238, 240, 245, 255), (unsigned)RGBA8(150, 158, 176, 255),
                  (unsigned)RGBA8(96, 186, 255, 255), (unsigned)RGBA8(34, 100, 196, 255), (unsigned)RGBA8(48, 53, 68, 255),
                  (unsigned)RGBA8(255, 120, 110, 255), (unsigned)RGBA8(178, 190, 214, 255) };
    else
        theme = { (unsigned)RGBA8(214, 228, 242, 255), (unsigned)RGBA8(62, 140, 214, 255), (unsigned)RGBA8(34, 104, 180, 255),
                  (unsigned)RGBA8(255, 255, 255, 255), (unsigned)RGBA8(170, 210, 250, 255), (unsigned)RGBA8(20, 24, 32, 255),
                  (unsigned)RGBA8(92, 100, 116, 255), (unsigned)RGBA8(20, 96, 186, 255), (unsigned)RGBA8(160, 214, 255, 255),
                  (unsigned)RGBA8(255, 255, 255, 255), (unsigned)RGBA8(196, 40, 30, 255), (unsigned)RGBA8(80, 92, 118, 255) };
    vita2d_set_clear_color(theme.bg);
}

// ---------------------------------------------------------------- text
static vita2d_pgf *pgf;
struct Extra { vita2d_font *font; FT_Face face; };
static std::vector<Extra> extras;
static FT_Library freetype;

static void load_fonts() {
    pgf = vita2d_load_default_pgf();
    if (FT_Init_FreeType(&freetype)) return;
    for (const char *name : {"NotoSansSymbols2-Regular", "NotoSansSymbols-Regular", "NotoSansMath-Regular",
                             "NotoEmoji-Regular"}) {
        std::string path = std::string("app0:fonts/") + name + ".ttf";
        Extra e = { nullptr, nullptr };
        if (FT_New_Face(freetype, path.c_str(), 0, &e.face)) continue;
        e.font = vita2d_load_font_file(path.c_str());
        if (e.font) extras.push_back(e);
    }
}
size_t utf8_next(const std::string &s, size_t i, uint32_t &code) {
    unsigned char c = s[i];
    int n = c < 0x80 ? 1 : (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : (c & 0xF8) == 0xF0 ? 4 : 1;
    if (i + n > s.size()) n = 1;
    code = n == 1 ? c : c & (0xFF >> (n + 1));
    for (int k = 1; k < n; k++) code = code << 6 | (s[i + k] & 63);
    return i + n;
}
static bool invisible(uint32_t c) {
    return (c >= 0xFE00 && c <= 0xFE0F) || c == 0x200D || c == 0x200B || (c >= 0x1F3FB && c <= 0x1F3FF) || c == '\r';
}
// -1 = the system font
static int font_of(uint32_t c) {
    if (c < 0x2070 || (c >= 0x2E80 && c <= 0x9FFF) || (c >= 0xAC00 && c <= 0xD7AF) || (c >= 0xF900 && c <= 0xFAFF) ||
        (c >= 0xFF00 && c <= 0xFFEF)) return -1;
    static std::unordered_map<uint32_t, int> known;
    auto found = known.find(c);
    if (found != known.end()) return found->second;
    int which = -1;
    for (size_t i = 0; i < extras.size(); i++)
        if (FT_Get_Char_Index(extras[i].face, c)) { which = (int)i; break; }
    known[c] = which;
    return which;
}
static unsigned font_size(float scale) { return (unsigned)(scale * 19 + 0.5f); }
static int char_width(uint32_t code, const std::string &bytes, float scale) {
    static std::unordered_map<uint64_t, int> known;
    if (invisible(code)) return 0;
    uint64_t key = (uint64_t)code << 16 | (uint64_t)(scale * 100);
    auto found = known.find(key);
    if (found != known.end()) return found->second;
    int f = font_of(code);
    int width = f < 0 ? vita2d_pgf_text_width(pgf, scale, bytes.c_str())
                      : vita2d_font_text_width(extras[f].font, font_size(scale), bytes.c_str());
    known[key] = width;
    return width;
}
// draws a string, changing font where the system one has no glyph; returns the width
static int draw_string(int x, int y, unsigned color, float scale, const std::string &text) {
    std::string part;
    int font = -1, at = x;
    auto flush = [&]() {
        if (part.empty()) return;
        if (font < 0) {
            vita2d_pgf_draw_text(pgf, at, y, color, scale, part.c_str());
            at += vita2d_pgf_text_width(pgf, scale, part.c_str());
        } else {
            vita2d_font_draw_text(extras[font].font, at, y, color, font_size(scale), part.c_str());
            at += vita2d_font_text_width(extras[font].font, font_size(scale), part.c_str());
        }
        part.clear();
    };
    for (size_t i = 0; i < text.size();) {
        uint32_t code;
        size_t next = utf8_next(text, i, code);
        if (!invisible(code) && code != '\n') {
            int f = font_of(code);
            if (f != font) { flush(); font = f; }
            part.append(text, i, next - i);
        }
        i = next;
    }
    flush();
    return at - x;
}
int text_width(const std::string &text, float scale) {
    int width = 0;
    for (size_t i = 0; i < text.size();) {
        uint32_t code;
        size_t next = utf8_next(text, i, code);
        if (code != '\n') width += char_width(code, text.substr(i, next - i), scale);
        i = next;
    }
    return width;
}
std::vector<Line> wrap(const std::string &text, const std::vector<uint8_t> *styles, float scale, int width,
                       int max_lines) {
    std::vector<Line> lines;
    size_t start = 0, n = text.size();
    while (start < n) {
        size_t i = start, space = std::string::npos, end = n, next_start = n;
        int used = 0, at_space = 0;
        for (; i < n;) {
            uint32_t code;
            size_t next = utf8_next(text, i, code);
            if (code == '\n') { end = i; next_start = next; break; }
            int w = char_width(code, text.substr(i, next - i), scale);
            if (used + w > width && i > start) {
                if (code != ' ' && space != std::string::npos) { end = space; used = at_space; next_start = space + 1; }
                else { end = i; next_start = code == ' ' ? next : i; }
                break;
            }
            if (code == ' ') { space = i; at_space = used; }
            used += w;
            i = next;
        }
        Line line;
        line.width = used;
        for (size_t a = start; a < end;) {
            int style = styles && a < styles->size() ? (*styles)[a] : 0;
            size_t b = a + 1;
            while (b < end && (styles && b < styles->size() ? (*styles)[b] : 0) == style) b++;
            line.runs.push_back({ text.substr(a, b - a), style });
            a = b;
        }
        lines.push_back(line);
        start = next_start;
        if (max_lines && (int)lines.size() == max_lines) break;
    }
    return lines;
}
void draw_line(int x, int y, const Line &line, float scale, unsigned color) {
    for (const Run &r : line.runs) {
        unsigned c = r.style & ST_ITALIC ? theme.action : r.style & ST_CODE ? theme.accent : color;
        int w = draw_string(x, y, c, scale, r.text);
        if (r.style & ST_BOLD) draw_string(x + 1, y, c, scale, r.text);
        if (r.style & ST_STRIKE) vita2d_draw_rectangle(x, y - 7, w, 2, c);
        x += w;
    }
}
void draw_text(int x, int y, unsigned color, float scale, const std::string &text, int max_width) {
    if (!max_width || text_width(text, scale) <= max_width) { draw_string(x, y, color, scale, text); return; }
    std::vector<Line> one = wrap(text, nullptr, scale, max_width - 24, 1);
    if (one.empty()) return;
    std::string s;
    for (const Run &r : one[0].runs) s += r.text;
    draw_string(x, y, color, scale, s + "...");
}

// ---------------------------------------------------------------- files
bool read_file(const std::string &path, std::string &out, size_t max) {
    FILE *f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    out.clear();
    char chunk[16384];
    size_t n;
    while ((n = std::fread(chunk, 1, sizeof chunk, f)) > 0) {
        if (out.size() + n > max) { std::fclose(f); return false; }
        out.append(chunk, n);
    }
    std::fclose(f);
    return true;
}
bool write_file(const std::string &path, const std::string &data) {
    std::string part = path + ".part";
    FILE *f = std::fopen(part.c_str(), "wb");
    if (!f) return false;
    bool ok = std::fwrite(data.data(), 1, data.size(), f) == data.size();
    ok = !std::fclose(f) && ok;
    if (!ok) { sceIoRemove(part.c_str()); return false; }
    sceIoRemove(path.c_str());
    return sceIoRename(part.c_str(), path.c_str()) >= 0;
}
void make_dir(const std::string &path) { sceIoMkdir(path.c_str(), 0777); }
static void walk(const std::string &path, long long &total, bool remove) {
    SceUID dir = sceIoDopen(path.c_str());
    if (dir < 0) return;
    SceIoDirent e;
    for (;;) {
        std::memset(&e, 0, sizeof e);
        if (sceIoDread(dir, &e) <= 0) break;
        std::string name = e.d_name, full = path + "/" + name;
        if (name == "." || name == "..") continue;
        if (SCE_S_ISDIR(e.d_stat.st_mode)) walk(full, total, remove);
        else { total += e.d_stat.st_size; if (remove) sceIoRemove(full.c_str()); }
    }
    sceIoDclose(dir);
    if (remove) sceIoRmdir(path.c_str());
}
long long folder_size(const std::string &path) { long long t = 0; walk(path, t, false); return t; }
void remove_tree(const std::string &path) { long long t = 0; walk(path, t, true); }

// ---------------------------------------------------------------- threads
struct Lock {
    SceUID id = -1;
    void make() { id = sceKernelCreateMutex("oc", 0, 0, nullptr); }
    void on() { sceKernelLockMutex(id, 1, nullptr); }
    void off() { sceKernelUnlockMutex(id, 1); }
};
struct Queue {
    Lock lock;
    SceUID ready = -1;
    std::deque<std::function<void()>> jobs;
    void add(std::function<void()> job, bool first = false) {
        lock.on();
        if (first) jobs.push_front(std::move(job)); else jobs.push_back(std::move(job));
        lock.off();
        sceKernelSignalSema(ready, 1);
    }
    static void *serve(void *arg) {
        Queue *q = (Queue *)arg;
        for (;;) {
            sceKernelWaitSema(q->ready, 1, nullptr);
            q->lock.on();
            std::function<void()> job;
            if (!q->jobs.empty()) { job = std::move(q->jobs.front()); q->jobs.pop_front(); }
            q->lock.off();
            if (job) job();
        }
        return nullptr;
    }
    void start(int threads) {
        lock.make();
        ready = sceKernelCreateSema("ocq", 0, 0, 10000, nullptr);
        pthread_attr_t attr;
        pthread_attr_init(&attr);
        pthread_attr_setstacksize(&attr, 0x40000);          // TLS needs room
        for (int i = 0; i < threads; i++) {
            pthread_t t;
            if (!pthread_create(&t, &attr, serve, this)) pthread_detach(t);
        }
        pthread_attr_destroy(&attr);
    }
};
static Queue api_queue, picture_queue;
static Lock posted_lock;
static std::deque<std::function<void()>> posted;
static int running;

void post(std::function<void()> fn) {
    posted_lock.on();
    posted.push_back(std::move(fn));
    posted_lock.off();
}
void run_job(std::function<void()> work, std::function<void()> done) {
    running++;
    net_cancel = 0;                                        // an earlier cancel must not stop this one
    api_queue.add([work, done]() {
        work();
        post([done]() { running--; if (done) done(); });
    });
}
int jobs_running() { return running; }
static void run_posted() {
    for (;;) {
        posted_lock.on();
        std::function<void()> fn;
        if (!posted.empty()) { fn = std::move(posted.front()); posted.pop_front(); }
        posted_lock.off();
        if (!fn) break;
        fn();
    }
}

// ---------------------------------------------------------------- pictures
struct Picture { vita2d_texture *texture = nullptr; bool asked = false; unsigned used = 0; };
static std::map<std::string, Picture> pictures;
static unsigned frame_number;

static std::string hashed(const std::string &s) {
    unsigned long long h = 1469598103934665603ULL;
    for (unsigned char c : s) h = (h ^ c) * 1099511628211ULL;
    char name[20];
    std::snprintf(name, sizeof name, "%016llx", h);
    return name;
}
static std::string avatar_url(const std::string &path) {
    std::string clean;
    for (size_t i = 0; i < path.size(); i++) {
        if (path[i] == '/') clean += '/';
        else clean += net_escape(std::string(1, path[i]));
    }
    return "https://characterai.io/i/200/static/avatars/" + clean + "?anim=0";
}
static void fetch_picture(const std::string &source) {      // on the picture thread
    bool local = !source.compare(0, 4, "ux0:");
    std::string data, error, cached = DATA "/cache/pictures/" + hashed(source);
    Image image;
    if (local) {
        if (read_file(source, data)) image = img_decode(data);
    } else if (read_file(cached, data)) {
        image = img_decode(data);
    } else if (source.find("..") == std::string::npos && net_public(avatar_url(source), data, error)) {
        image = img_decode(data);
        if (image.ok()) write_file(cached, data);
    }
    if (image.ok()) image = img_square(image, 128);
    post([source, image]() {
        auto found = pictures.find(source);
        if (found == pictures.end() || !image.ok() || found->second.texture) return;
        vita2d_texture *t = vita2d_create_empty_texture(image.w, image.h);
        if (!t) return;
        uint8_t *d = (uint8_t *)vita2d_texture_get_datap(t);
        unsigned stride = vita2d_texture_get_stride(t);
        for (int y = 0; y < image.h; y++) std::memcpy(d + y * stride, &image.rgba[(size_t)y * image.w * 4], image.w * 4);
        vita2d_texture_set_filters(t, SCE_GXM_TEXTURE_FILTER_LINEAR, SCE_GXM_TEXTURE_FILTER_LINEAR);
        found->second.texture = t;
    });
}
void draw_picture(const std::string &source, int x, int y, int side) {
    Picture &p = pictures[source];
    p.used = frame_number;
    if (p.texture) {
        float scale = (float)side / vita2d_texture_get_width(p.texture);
        vita2d_draw_texture_scale(p.texture, x, y, scale, scale);
        return;
    }
    // a plain face while there is nothing to show
    vita2d_draw_rectangle(x, y, side, side, theme.theirs);
    vita2d_draw_fill_circle(x + side / 2, y + side * 0.38f, side * 0.18f, theme.dim);
    vita2d_draw_rectangle(x + side * 0.2f, y + side * 0.64f, side * 0.6f, side * 0.26f, theme.dim);
    if (!source.empty() && !p.asked) {
        p.asked = true;
        std::string copy = source;
        picture_queue.add([copy]() { fetch_picture(copy); }, true);
    }
}
static void trim_pictures() {                               // only between two frames
    if (pictures.size() < 150) return;
    vita2d_wait_rendering_done();
    for (auto it = pictures.begin(); it != pictures.end();) {
        if (it->second.used + 120 < frame_number) {
            if (it->second.texture) vita2d_free_texture(it->second.texture);
            it = pictures.erase(it);
        } else ++it;
    }
}
void forget_pictures() {
    post([]() {
        vita2d_wait_rendering_done();
        for (auto &p : pictures)
            if (p.second.texture) vita2d_free_texture(p.second.texture);
        pictures.clear();
    });
}

// ---------------------------------------------------------------- keyboard
static SceWChar16 ime_title[SCE_IME_DIALOG_MAX_TITLE_LENGTH], ime_initial[SCE_IME_DIALOG_MAX_TEXT_LENGTH + 1],
    ime_input[SCE_IME_DIALOG_MAX_TEXT_LENGTH + 1];
static std::function<void(const std::string &)> ime_done;
static bool typing;

static void to_utf16(const std::string &in, SceWChar16 *out, int cap) {
    int n = 0;
    for (size_t i = 0; i < in.size() && n < cap - 2;) {
        uint32_t c;
        i = utf8_next(in, i, c);
        if (c < 0x10000) out[n++] = (SceWChar16)c;
        else {
            out[n++] = (SceWChar16)(0xD800 + ((c - 0x10000) >> 10));
            out[n++] = (SceWChar16)(0xDC00 + ((c - 0x10000) & 0x3FF));
        }
    }
    out[n] = 0;
}
static std::string to_utf8(const SceWChar16 *in) {
    std::string out;
    while (*in) {
        unsigned c = *in++;
        if (c >= 0xD800 && c < 0xDC00 && *in >= 0xDC00 && *in < 0xE000)
            c = 0x10000 + ((c - 0xD800) << 10) + (*in++ - 0xDC00);
        if (c < 0x80) out += (char)c;
        else if (c < 0x800) { out += (char)(0xC0 | c >> 6); out += (char)(0x80 | (c & 63)); }
        else if (c < 0x10000) {
            out += (char)(0xE0 | c >> 12); out += (char)(0x80 | (c >> 6 & 63)); out += (char)(0x80 | (c & 63));
        } else {
            out += (char)(0xF0 | c >> 18); out += (char)(0x80 | (c >> 12 & 63));
            out += (char)(0x80 | (c >> 6 & 63)); out += (char)(0x80 | (c & 63));
        }
    }
    return out;
}
void ask(const std::string &title, const std::string &initial, int max, bool multiline,
         std::function<void(const std::string &)> done) {
    if (typing) return;
    max = std::min(max, SCE_IME_DIALOG_MAX_TEXT_LENGTH);
    to_utf16(title, ime_title, SCE_IME_DIALOG_MAX_TITLE_LENGTH);
    to_utf16(initial, ime_initial, max + 1);
    std::memset(ime_input, 0, sizeof ime_input);
    SceImeDialogParam p;
    sceImeDialogParamInit(&p);
    p.type = SCE_IME_TYPE_DEFAULT;
    p.dialogMode = SCE_IME_DIALOG_DIALOG_MODE_WITH_CANCEL;
    p.option = multiline ? SCE_IME_OPTION_MULTILINE : 0;
    p.title = ime_title;
    p.maxTextLength = max;
    p.initialText = ime_initial;
    p.inputTextBuffer = ime_input;
    if (sceImeDialogInit(&p) < 0) { notice("Could not open the keyboard."); return; }
    ime_done = done;
    typing = true;
}
static void keyboard_step() {
    if (!typing || sceImeDialogGetStatus() != SCE_COMMON_DIALOG_STATUS_FINISHED) return;
    SceImeDialogResult result;
    std::memset(&result, 0, sizeof result);
    sceImeDialogGetResult(&result);
    sceImeDialogTerm();
    typing = false;
    auto done = ime_done;
    ime_done = nullptr;
    if (result.button == SCE_IME_DIALOG_BUTTON_ENTER && done) done(to_utf8(ime_input));
}

// ---------------------------------------------------------------- popups
struct Popup { std::string title; std::vector<Choice> choices; int selected = 0; };
static std::unique_ptr<Popup> popup;
static std::string toast_text;
static unsigned toast_until;

void menu(const std::string &title, std::vector<Choice> choices) {
    popup.reset(new Popup());
    popup->title = title;
    popup->choices = std::move(choices);
}
void confirm(const std::string &question, const std::string &yes, std::function<void()> fn) {
    menu(question, { { "Cancel", nullptr }, { yes, fn, true } });
}
void notice(const std::string &text) { menu(text, { { "OK", nullptr } }); }
void toast(const std::string &text) { toast_text = text; toast_until = frame_number + 240; }

#define CHOICE_H 46
struct Box { int x, y, w, h, list_y, first, shown; std::vector<Line> title; };
static Box popup_box() {
    Box b;
    b.w = 640;
    b.title = wrap(popup->title, nullptr, 1.0f, b.w - 48, 6);
    b.shown = std::min((int)popup->choices.size(), 7);
    b.h = 24 + (int)b.title.size() * 26 + b.shown * CHOICE_H + 16;
    b.x = (W - b.w) / 2;
    b.y = (H - b.h) / 2;
    b.list_y = b.y + 24 + (int)b.title.size() * 26;
    b.first = std::max(0, std::min(popup->selected - 3, (int)popup->choices.size() - b.shown));
    return b;
}
static void choose(int i) {
    std::unique_ptr<Popup> closing = std::move(popup);
    if (i >= 0 && i < (int)closing->choices.size() && closing->choices[i].fn) closing->choices[i].fn();
}
static void draw_popup() {
    Box b = popup_box();
    vita2d_draw_rectangle(0, 0, W, H, RGBA8(0, 0, 0, 160));
    vita2d_draw_rectangle(b.x, b.y, b.w, b.h, theme.card);
    vita2d_draw_rectangle(b.x, b.y, b.w, 4, theme.accent);
    for (size_t i = 0; i < b.title.size(); i++) draw_line(b.x + 24, b.y + 34 + (int)i * 26, b.title[i], 1.0f, theme.text);
    for (int k = 0; k < b.shown; k++) {
        int i = b.first + k, y = b.list_y + k * CHOICE_H;
        if (i == popup->selected) vita2d_draw_rectangle(b.x + 12, y, b.w - 24, CHOICE_H - 4, theme.select);
        const Choice &c = popup->choices[i];
        draw_text(b.x + 28, y + 29, c.danger ? theme.red : theme.text, 1.05f, c.label, b.w - 56);
    }
}

// ---------------------------------------------------------------- screens
static std::vector<ScreenPtr> roots, stack;
static std::vector<std::string> tab_names;
static int tab;
std::function<void()> corner_secret;
std::function<void()> every_frame;

ScreenPtr current() { return stack.empty() ? roots[tab] : stack.back(); }
static void arrive() {
    ScreenPtr s = current();
    if (!s->started) { s->started = true; s->start(); }
    s->shown();
    s->rebuild();
}
void push(ScreenPtr screen) { stack.push_back(screen); arrive(); }
void pop() { if (!stack.empty()) { stack.pop_back(); arrive(); } }
void pop_if(Screen *screen) { if (!stack.empty() && stack.back().get() == screen) pop(); }
void replace(ScreenPtr screen) { if (!stack.empty()) stack.pop_back(); push(screen); }
void set_tabs(std::vector<ScreenPtr> tabs, std::vector<std::string> names, int selected) {
    roots = std::move(tabs);
    tab_names = std::move(names);
    stack.clear();
    tab = selected;
    arrive();
}
void cut_stack(const std::function<bool(Screen *)> &from) {
    for (size_t i = 0; i < stack.size(); i++)
        if (from(stack[i].get())) { stack.resize(i); return; }
}
void switch_tab(int t) {
    if (t < 0 || t >= (int)roots.size()) return;
    tab = t;
    stack.clear();
    arrive();
}

#define LINE_H 27
Item &Screen::header(const std::string &t) { items.push_back(Item()); items.back().kind = Item::HEADER; items.back().title = t; return items.back(); }
Item &Screen::text(const std::string &t) { items.push_back(Item()); items.back().kind = Item::TEXT; items.back().title = t; return items.back(); }
Item &Screen::row(const std::string &t, const std::string &s) { items.push_back(Item()); items.back().title = t; items.back().sub = s; return items.back(); }
Item &Screen::button(const std::string &t, std::function<void()> ok) {
    items.push_back(Item());
    items.back().kind = Item::BUTTON;
    items.back().title = t;
    items.back().ok = ok;
    return items.back();
}
void Screen::layout() {
    int y = 8;
    for (Item &i : items) {
        i.lines.clear();
        i.y = y;
        switch (i.kind) {
        case Item::ROW:
            i.h = i.sub.empty() && !i.has_picture ? 56 : 80;
            break;
        case Item::BUTTON: i.h = 52; break;
        case Item::HEADER: i.h = 40; break;
        case Item::PROFILE: i.h = 180; break;
        case Item::TEXT:
            i.lines = wrap(i.title, i.styles.empty() ? nullptr : &i.styles, 1.0f, W - 80);
            i.h = (int)i.lines.size() * LINE_H + 16;
            break;
        case Item::BUBBLE: {
            static std::unordered_map<std::string, std::vector<Line>> wrapped;
            std::string key = i.title + '\0' + std::string(i.styles.begin(), i.styles.end());
            auto found = wrapped.find(key);
            if (found == wrapped.end()) {
                if (wrapped.size() > 1500) wrapped.clear();
                found = wrapped.emplace(key, wrap(i.title, i.styles.empty() ? nullptr : &i.styles, 1.05f, 680)).first;
            }
            i.lines = found->second;
            i.h = std::max(1, (int)i.lines.size()) * LINE_H + 30;
            break;
        }
        }
        y += i.h;
    }
    height = y + 8;
}
int Screen::max_scroll() const { return std::max(0, height - (H - TOP - FOOT)); }
void Screen::rebuild() {
    items.clear();
    build();
    layout();
    if (selected >= (int)items.size()) selected = (int)items.size() - 1;
    if (selected >= 0 && !items[selected].selectable()) selected = -1;
    scroll = std::max(0.0f, std::min(scroll, (float)max_scroll()));
}

// ---- moving about
static bool visible(const Screen &s, int i) {
    const Item &it = s.items[i];
    return it.y + it.h > s.scroll + 4 && it.y < s.scroll + H - TOP - FOOT - 4;
}
static void show_item(Screen &s, int i, bool down) {
    const Item &it = s.items[i];
    int view = H - TOP - FOOT;
    if (it.h > view) s.scroll = down ? it.y - 8 : it.y + it.h - view + 8;
    else if (it.y < s.scroll) s.scroll = it.y - 8;
    else if (it.y + it.h > s.scroll + view) s.scroll = it.y + it.h - view + 8;
}
static void clamp(Screen &s) { s.scroll = std::max(0.0f, std::min(s.scroll, (float)s.max_scroll())); }
static void edges(Screen &s) {
    if (s.scroll >= s.max_scroll() - 100) s.at_bottom();
    if (s.scroll <= 40) s.at_top();
}
static void move(Screen &s, int step) {
    int n = (int)s.items.size(), view = H - TOP - FOOT;
    bool down = step > 0;
    if (s.selected >= n) s.selected = -1;
    if (s.selected < 0 || !visible(s, s.selected)) {        // take up what is on screen
        for (int k = 0; k < n; k++) {
            int i = down ? k : n - 1 - k;
            if (s.items[i].selectable() && visible(s, i)) { s.selected = i; return; }
        }
    } else {
        const Item &it = s.items[s.selected];               // a tall one is read through first
        if (down && it.y + it.h > s.scroll + view + 4) { s.scroll += 80; clamp(s); edges(s); return; }
        if (!down && it.y < s.scroll - 4) { s.scroll -= 80; clamp(s); edges(s); return; }
    }
    int i = s.selected < 0 ? (down ? 0 : n - 1) : s.selected + step;
    while (i >= 0 && i < n && !s.items[i].selectable()) i += step;
    if (i >= 0 && i < n && s.items[i].y < s.scroll + view + 120 && s.items[i].y + s.items[i].h > s.scroll - 120) {
        s.selected = i;
        show_item(s, i, down);
    } else {
        s.scroll += step * 80;
    }
    clamp(s);
    edges(s);
}
static void activate(ScreenPtr s, int i, bool hold) {
    if (i < 0 || i >= (int)s->items.size()) return;
    s->selected = i;
    auto fn = hold ? s->items[i].hold : s->items[i].ok;    // a copy: the call may rebuild the list
    if (fn) fn();
}

// ---- drawing
static const char *glyph_of(unsigned button) {
    return button == SCE_CTRL_TRIANGLE ? "\xe2\x96\xb3" : button == SCE_CTRL_SQUARE ? "\xe2\x96\xa1" : "START";
}
struct Hit { int x, w; std::function<void()> fn; };
static std::vector<Hit> hits;                                 // the footer's buttons, for touch

static void gradient(int y, int h, unsigned a, unsigned b) {
    for (int i = 0; i < h; i += 4) {
        float t = (float)i / h;
        unsigned c = 0;
        for (int k = 0; k < 32; k += 8)
            c |= (unsigned)(((a >> k) & 255) * (1 - t) + ((b >> k) & 255) * t) << k;
        vita2d_draw_rectangle(0, y + i, W, std::min(4, h - i), c);
    }
}
static void draw_item(Screen &s, int index, int y) {
    Item &i = s.items[index];
    bool chosen = index == s.selected;
    switch (i.kind) {
    case Item::HEADER:
        draw_text(28, y + 30, theme.accent, 1.0f, i.title, W - 56);
        vita2d_draw_rectangle(28, y + 37, W - 56, 1, theme.accent);
        break;
    case Item::TEXT:
        if (chosen) vita2d_draw_rectangle(16, y, W - 32, i.h, theme.select);
        for (size_t k = 0; k < i.lines.size(); k++) {
            int ly = y + 26 + (int)k * LINE_H;
            if (ly > 0 && ly < H + LINE_H) draw_line(40, ly, i.lines[k], 1.0f, theme.text);
        }
        break;
    case Item::BUTTON:
        vita2d_draw_rectangle(180, y + 4, W - 360, i.h - 8, chosen ? theme.select : theme.card);
        if (chosen) vita2d_draw_rectangle(180, y + 4, 6, i.h - 8, theme.accent);
        draw_text((W - std::min(text_width(i.title, 1.1f), W - 400)) / 2, y + 33, theme.text, 1.1f, i.title, W - 400);
        break;
    case Item::ROW: {
        vita2d_draw_rectangle(16, y + 3, W - 32, i.h - 6, chosen ? theme.select : theme.card);
        if (chosen) vita2d_draw_rectangle(16, y + 3, 6, i.h - 6, theme.accent);
        int x = 36, right = W - 40;
        if (i.has_picture) { draw_picture(i.picture, 32, y + 8, 64); x = 112; }
        if (i.checked) { draw_text(W - 64, y + i.h / 2 + 8, theme.accent, 1.3f, "\xe2\x9c\x93"); right = W - 80; }
        if (!i.value.empty()) {
            int w = std::min(text_width(i.value, 1.0f), 520);
            draw_text(right - w, y + i.h / 2 + 7, theme.dim, 1.0f, i.value, 520);
            right -= w + 16;
        }
        if (i.sub.empty()) draw_text(x, y + i.h / 2 + 8, theme.text, 1.1f, i.title, right - x);
        else {
            draw_text(x, y + 33, theme.text, 1.15f, i.title, right - x);
            draw_text(x, y + 62, theme.dim, 0.95f, i.sub, right - x);
        }
        break;
    }
    case Item::BUBBLE: {
        int widest = 30;
        for (const Line &l : i.lines) widest = std::max(widest, l.width);
        int w = widest + 34, x = i.me ? W - 24 - w : 80, h = i.h - 10;
        if (chosen) vita2d_draw_rectangle(x - 3, y + 2, w + 6, h + 6, theme.accent);
        vita2d_draw_rectangle(x, y + 5, w, h, i.me ? theme.mine : theme.theirs);
        if (!i.me) draw_picture(i.picture, 20, y + 5, 48);
        for (size_t k = 0; k < i.lines.size(); k++) {
            int ly = y + 33 + (int)k * LINE_H;
            if (ly > 0 && ly < H + LINE_H) draw_line(x + 16, ly, i.lines[k], 1.05f, theme.text);
        }
        break;
    }
    case Item::PROFILE:
        draw_picture(i.picture, (W - 100) / 2, y + 8, 100);
        draw_text((W - std::min(text_width(i.title, 1.3f), W - 80)) / 2, y + 140, theme.text, 1.3f, i.title, W - 80);
        draw_text((W - std::min(text_width(i.sub, 0.95f), W - 80)) / 2, y + 168, theme.dim, 0.95f, i.sub, W - 80);
        break;
    }
}
static void draw_screen() {
    ScreenPtr s = current();
    if (s->items.empty()) {
        std::string what = s->loading ? "Loading..." : s->empty;
        std::vector<Line> lines = wrap(what, nullptr, 1.1f, W - 160);
        for (size_t k = 0; k < lines.size(); k++)
            draw_line((W - lines[k].width) / 2, TOP + 120 + (int)k * 30, lines[k], 1.1f, theme.dim);
    }
    for (int i = 0; i < (int)s->items.size(); i++) {
        int y = TOP + s->items[i].y - (int)s->scroll;
        if (y + s->items[i].h < TOP || y > H - FOOT) continue;
        draw_item(*s, i, y);
    }
    s->overlay();
    // the bar at the top: tabs on the first screens, the title further in
    gradient(0, TOP, theme.bar, theme.bar2);
    unsigned white = RGBA8(255, 255, 255, 255), faint = RGBA8(190, 208, 235, 255);
    if (stack.empty()) {
        draw_text(14, 36, faint, 0.9f, "L");
        for (int t = 0; t < (int)tab_names.size(); t++) {
            int x = 50 + t * 190;
            if (t == tab) vita2d_draw_rectangle(x, TOP - 6, 180, 6, white);
            draw_text(x + (180 - text_width(tab_names[t], 1.15f)) / 2, 37, t == tab ? white : faint, 1.15f, tab_names[t]);
        }
        draw_text(50 + 190 * (int)tab_names.size() + 4, 36, faint, 0.9f, "R");
    } else {
        draw_text(20, 37, faint, 1.3f, "\xe2\x80\xb9");
        draw_text(52, 37, white, 1.2f, s->title, W - 220);
    }
    if (s->loading || jobs_running()) {
        for (int k = 0; k < 3; k++)
            vita2d_draw_fill_circle(W - 60 + k * 16, 28, (frame_number / 12) % 3 == (unsigned)k ? 6 : 3, white);
    }
    // the bar at the bottom: what the buttons do
    vita2d_draw_rectangle(0, H - FOOT, W, FOOT, theme.bar2);
    hits.clear();
    int x = 20;
    for (const Action &a : s->actions()) {
        std::string label = std::string(glyph_of(a.button)) + "  " + a.label;
        int w = text_width(label, 1.0f);
        draw_text(x, H - 13, white, 1.0f, label);
        hits.push_back({ x - 12, w + 24, a.fn });
        x += w + 40;
    }
    if (!stack.empty()) {
        std::string label = "\xe2\x97\x8b  Back";
        draw_text(W - 20 - text_width(label, 1.0f), H - 13, faint, 1.0f, label);
    }
    if (frame_number < toast_until) {
        std::vector<Line> lines = wrap(toast_text, nullptr, 1.0f, W - 120, 3);
        int h = (int)lines.size() * 26 + 20, y = H - FOOT - h - 8;
        vita2d_draw_rectangle(40, y, W - 80, h, RGBA8(0, 0, 0, 225));
        for (size_t k = 0; k < lines.size(); k++) draw_line(60, y + 29 + (int)k * 26, lines[k], 1.0f, white);
    }
}

// ---------------------------------------------------------------- input
struct Touch { bool down = false, moved = false, held = false; int x0 = 0, y0 = 0, x = 0, y = 0; unsigned since = 0; float speed = 0; };
static Touch touch;
static int corner_taps;
static unsigned corner_last;

static void back() {
    ScreenPtr s = current();
    if (s->back()) return;
    pop();
}
static void tap(int x, int y) {
    if (popup) {
        Box b = popup_box();
        if (x < b.x || x > b.x + b.w || y < b.y || y > b.y + b.h) { popup.reset(); return; }
        int k = y >= b.list_y ? (y - b.list_y) / CHOICE_H : -1;
        if (k >= 0 && k < b.shown) choose(b.first + k);
        return;
    }
    if (y < TOP) {
        if (x < 70 && stack.empty()) {                       // the hidden corner
            corner_taps = frame_number - corner_last < 60 ? corner_taps + 1 : 1;
            corner_last = frame_number;
            if (corner_taps >= 5 && corner_secret) { corner_taps = 0; corner_secret(); }
        } else if (stack.empty()) {
            int t = (x - 50) / 190;
            if (x >= 50 && t < (int)roots.size()) switch_tab(t);
        } else if (x < 200) back();
        return;
    }
    if (y >= H - FOOT) {
        if (!stack.empty() && x > W - 150) { back(); return; }
        for (const Hit &h : hits)
            if (x >= h.x && x < h.x + h.w) { auto fn = h.fn; if (fn) fn(); return; }
        return;
    }
    ScreenPtr s = current();
    int at = y - TOP + (int)s->scroll;
    for (int i = 0; i < (int)s->items.size(); i++)
        if (at >= s->items[i].y && at < s->items[i].y + s->items[i].h) {
            if (s->items[i].kind == Item::BUBBLE) activate(s, i, true);
            else activate(s, i, false);
            return;
        }
}
static void touch_step() {
    SceTouchData data;
    std::memset(&data, 0, sizeof data);
    sceTouchPeek(SCE_TOUCH_PORT_FRONT, &data, 1);
    bool down = data.reportNum > 0;
    if (down) { touch.x = data.report[0].x / 2; touch.y = data.report[0].y / 2; }
    ScreenPtr s = current();
    if (down && !touch.down) {
        touch.x0 = touch.x;
        touch.y0 = touch.y;
        touch.since = frame_number;
        touch.moved = touch.held = false;
        touch.speed = 0;
    } else if (down) {
        static int last_y;
        if (!touch.moved && (std::abs(touch.x - touch.x0) > 16 || std::abs(touch.y - touch.y0) > 16)) {
            touch.moved = true;
            last_y = touch.y;
        }
        if (touch.moved && !popup) {
            touch.speed = (float)(last_y - touch.y);
            s->scroll += touch.speed;
            clamp(*s);
            last_y = touch.y;
            edges(*s);
        } else if (!touch.held && !popup && frame_number - touch.since > 30 && touch.y > TOP && touch.y < H - FOOT) {
            touch.held = true;                               // long press: the item's menu
            int at = touch.y - TOP + (int)s->scroll;
            for (int i = 0; i < (int)s->items.size(); i++)
                if (at >= s->items[i].y && at < s->items[i].y + s->items[i].h) { activate(s, i, true); break; }
        }
    } else if (touch.down) {
        if (!touch.moved && !touch.held) tap(touch.x0, touch.y0);
    } else if (std::fabs(touch.speed) > 0.5f) {              // glide on after a flick
        s->scroll += touch.speed;
        touch.speed *= 0.92f;
        clamp(*s);
        edges(*s);
    }
    touch.down = down;
}
static void pad_step() {
    static unsigned before;
    static int repeat;
    SceCtrlData pad;
    std::memset(&pad, 0, sizeof pad);
    sceCtrlPeekBufferPositive(0, &pad, 1);
    unsigned pressed = pad.buttons & ~before, held = pad.buttons;
    before = pad.buttons;
    if (held & (SCE_CTRL_UP | SCE_CTRL_DOWN)) {             // held arrows repeat
        repeat = (pressed & (SCE_CTRL_UP | SCE_CTRL_DOWN)) ? 0 : repeat + 1;
        if (repeat > 18 && repeat % 5 == 0) pressed |= held & (SCE_CTRL_UP | SCE_CTRL_DOWN);
    } else repeat = 0;
    if (popup) {
        int n = (int)popup->choices.size();
        if (pressed & SCE_CTRL_UP) popup->selected = (popup->selected + n - 1) % n;
        if (pressed & SCE_CTRL_DOWN) popup->selected = (popup->selected + 1) % n;
        if (pressed & SCE_CTRL_CIRCLE) popup.reset();
        else if (pressed & SCE_CTRL_CROSS) choose(popup->selected);
        return;
    }
    ScreenPtr s = current();
    if (stack.empty() && (pressed & (SCE_CTRL_LTRIGGER | SCE_CTRL_RTRIGGER))) {
        int n = (int)roots.size();
        switch_tab((tab + ((pressed & SCE_CTRL_RTRIGGER) ? 1 : n - 1)) % n);
        return;
    }
    if (!stack.empty()) {
        if (held & SCE_CTRL_LTRIGGER) { s->scroll -= 28; clamp(*s); edges(*s); }
        if (held & SCE_CTRL_RTRIGGER) { s->scroll += 28; clamp(*s); edges(*s); }
    }
    int stick = pad.ly - 128;
    if (stick > 40 || stick < -40) { s->scroll += stick / 7; clamp(*s); edges(*s); }
    if (pressed & SCE_CTRL_UP) move(*s, -1);
    if (pressed & SCE_CTRL_DOWN) move(*s, 1);
    if (pressed & SCE_CTRL_CIRCLE) { back(); return; }
    if (pressed & SCE_CTRL_CROSS) {
        if (s->selected >= 0 && s->selected < (int)s->items.size() && visible(*s, s->selected))
            activate(s, s->selected, s->items[s->selected].kind == Item::BUBBLE);
        return;
    }
    for (unsigned button : { SCE_CTRL_TRIANGLE, SCE_CTRL_SQUARE, SCE_CTRL_START, SCE_CTRL_SELECT }) {
        if (!(pressed & button)) continue;
        unsigned as = button == SCE_CTRL_SELECT ? (unsigned)SCE_CTRL_START : button;
        // START on a selected row opens that row's menu when the screen has no menu of its own
        for (const Action &a : s->actions())
            if (a.button == as) { auto fn = a.fn; fn(); return; }
        if (as == SCE_CTRL_START && s->selected >= 0) activate(s, s->selected, true);
        return;
    }
}

// ---------------------------------------------------------------- the loop
void core_start() {
    sceSysmoduleLoadModule(SCE_SYSMODULE_IME);
    SceAppUtilInitParam init;
    SceAppUtilBootParam boot;
    std::memset(&init, 0, sizeof init);
    std::memset(&boot, 0, sizeof boot);
    sceAppUtilInit(&init, &boot);
    SceCommonDialogConfigParam config;
    sceCommonDialogConfigParamInit(&config);
    sceCommonDialogSetConfigParam(&config);
    sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG);
    sceTouchSetSamplingState(SCE_TOUCH_PORT_FRONT, SCE_TOUCH_SAMPLING_STATE_START);
    vita2d_init();
    load_fonts();
    set_dark(true);
    make_dir("ux0:data");
    make_dir(DATA);
    make_dir(DATA "/cache");
    make_dir(DATA "/cache/pictures");
    posted_lock.make();
    api_queue.start(3);
    picture_queue.start(2);
}
void core_loop() {
    for (;;) {
        frame_number++;
        if (every_frame) every_frame();
        run_posted();
        keyboard_step();
        if (!typing) {
            pad_step();
            touch_step();
        }
        if (jobs_running()) sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DEFAULT);
        trim_pictures();
        vita2d_start_drawing();
        vita2d_clear_screen();
        draw_screen();
        if (popup) draw_popup();
        vita2d_end_drawing();
        vita2d_common_dialog_update();
        vita2d_swap_buffers();
    }
}
