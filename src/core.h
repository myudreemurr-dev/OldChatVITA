// Drawing, text, pictures, background jobs, the keyboard, popups and the list screens everything is made of.
#pragma once
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>
#include <vita2d.h>

#define W 960
#define H 544
#define TOP 56
#define FOOT 40
#define DATA "ux0:data/OldChat"

enum { ST_ITALIC = 1, ST_BOLD = 2, ST_CODE = 4, ST_STRIKE = 8 };   // md.h's values

struct Theme { unsigned bg, bar, bar2, card, select, text, dim, accent, mine, theirs, red, action; };
extern Theme theme;
void set_dark(bool dark);
bool is_dark();

// ---- text
struct Run { std::string text; int style; };
struct Line { std::vector<Run> runs; int width = 0; };
std::vector<Line> wrap(const std::string &text, const std::vector<uint8_t> *styles, float scale, int width,
                       int max_lines = 0);
void draw_line(int x, int y, const Line &line, float scale, unsigned color);
int text_width(const std::string &text, float scale);
void draw_text(int x, int y, unsigned color, float scale, const std::string &text, int max_width = 0);
size_t utf8_next(const std::string &s, size_t i, uint32_t &code);

// ---- files
bool read_file(const std::string &path, std::string &out, size_t max = 24 * 1024 * 1024);
bool write_file(const std::string &path, const std::string &data);
void make_dir(const std::string &path);
long long folder_size(const std::string &path);
void remove_tree(const std::string &path);

// ---- background jobs: work runs on another thread, then done on the drawing thread
void run_job(std::function<void()> work, std::function<void()> done);
void post(std::function<void()> fn);                    // from any thread
int jobs_running();

// ---- pictures: a Character.AI avatar path, or a file starting with "ux0:"
void draw_picture(const std::string &source, int x, int y, int side);
void forget_pictures();

// ---- keyboard, popups
void ask(const std::string &title, const std::string &initial, int max, bool multiline,
         std::function<void(const std::string &)> done);
struct Choice { std::string label; std::function<void()> fn; bool danger = false; };
void menu(const std::string &title, std::vector<Choice> choices);
void confirm(const std::string &question, const std::string &yes, std::function<void()> fn);
void notice(const std::string &text);                   // stays until closed
void toast(const std::string &text);                    // goes by itself

// ---- screens
struct Item {
    enum Kind { ROW, TEXT, HEADER, BUTTON, BUBBLE, PROFILE };
    Kind kind = ROW;
    std::string title, sub, value, picture;
    bool checked = false, me = false, has_picture = false;
    std::vector<uint8_t> styles;                        // of title, for bubbles
    std::function<void()> ok, hold;                     // Cross or tap; Start or long press
    int y = 0, h = 0;
    std::vector<Line> lines;
    bool selectable() const { return ok || hold; }
};
struct Action { unsigned button; std::string label; std::function<void()> fn; };   // Triangle, Square, Start

struct Screen : std::enable_shared_from_this<Screen> {
    std::string title, empty;
    std::vector<Item> items;
    int selected = -1;
    float scroll = 0;
    int height = 0;
    bool loading = false, started = false;
    virtual ~Screen() {}
    virtual void start() {}                             // first time it is shown
    virtual void shown() {}                             // each time it comes back
    virtual void build() {}                             // fills items
    virtual std::vector<Action> actions() { return {}; }
    virtual void at_bottom() {}
    virtual void at_top() {}
    virtual void overlay() {}                           // drawn over the list
    virtual bool back() { return false; }               // true = Circle was used here
    void rebuild();
    void layout();
    int max_scroll() const;
    void to_bottom() { scroll = (float)max_scroll(); }
    Item &header(const std::string &text);
    Item &text(const std::string &text);
    Item &row(const std::string &title, const std::string &sub = "");
    Item &button(const std::string &title, std::function<void()> ok);
};
typedef std::shared_ptr<Screen> ScreenPtr;

void push(ScreenPtr screen);
void pop();
void pop_if(Screen *screen);                            // pop, if it is still the one shown
void replace(ScreenPtr screen);
ScreenPtr current();
void set_tabs(std::vector<ScreenPtr> tabs, std::vector<std::string> names, int selected);
void switch_tab(int tab);
extern std::function<void()> corner_secret;             // five quick taps in the top left corner
extern std::function<void()> every_frame;
void cut_stack(const std::function<bool(Screen *)> &from);   // drops the first match and all above it

void core_start();
void core_loop();
