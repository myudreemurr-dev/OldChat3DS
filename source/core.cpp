// The 3DS side of core.h. Both screens show one tall column, W wide: it starts under the title on the top screen
// and goes on down the touch screen.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <map>
#include <unordered_map>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#include <3ds.h>
#include "core.h"
#include "img.h"
#include "net.h"

#define TOP_W 400
#define BAR 22                                           // the title bar, on the top screen
#define UPPER (240 - BAR)                                // what the top screen shows of the column
#define TABS 22
#define ACTIONS 24

// ---------------------------------------------------------------- theme
Theme theme;
static bool dark_now = true;
bool is_dark() { return dark_now; }
#define RGB(r, g, b) C2D_Color32(r, g, b, 255)
void set_dark(bool dark) {
    dark_now = dark;
    if (dark)
        theme = { RGB(18, 20, 27), RGB(28, 52, 96), RGB(18, 34, 66), RGB(32, 36, 47), RGB(52, 78, 128),
                  RGB(238, 240, 245), RGB(150, 158, 176), RGB(96, 186, 255), RGB(34, 100, 196), RGB(48, 53, 68),
                  RGB(255, 120, 110), RGB(178, 190, 214) };
    else
        theme = { RGB(214, 228, 242), RGB(62, 140, 214), RGB(34, 104, 180), RGB(255, 255, 255), RGB(170, 210, 250),
                  RGB(20, 24, 32), RGB(92, 100, 116), RGB(20, 96, 186), RGB(160, 214, 255), RGB(255, 255, 255),
                  RGB(196, 40, 30), RGB(80, 92, 118) };
}

// ---------------------------------------------------------------- text
// The shared code asks for scales around 1.0, meaning "normal": here that is citro2d's 0.5.
#define FONT(scale) ((scale) * 0.48f)
static C2D_TextBuf textbuf;
static float unit;                                       // 30 / cell height, as citro2d scales the system font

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
static float char_width(uint32_t code, float scale) {
    static std::unordered_map<uint32_t, float> known;
    if (invisible(code)) return 0;
    auto found = known.find(code);
    if (found == known.end()) {
        int glyph = fontGlyphIndexFromCodePoint(NULL, code);
        found = known.emplace(code, fontGetCharWidthInfo(NULL, glyph)->charWidth * unit).first;
    }
    return found->second * FONT(scale);
}
int text_width(const std::string &text, float scale) {
    float width = 0;
    for (size_t i = 0; i < text.size();) {
        uint32_t code;
        i = utf8_next(text, i, code);
        if (code != '\n') width += char_width(code, scale);
    }
    return (int)std::ceil(width);
}
std::vector<Line> wrap(const std::string &text, const std::vector<uint8_t> *styles, float scale, int width,
                       int max_lines) {
    std::vector<Line> lines;
    size_t start = 0, n = text.size();
    while (start < n) {
        size_t i = start, space = std::string::npos, end = n, next_start = n;
        float used = 0, at_space = 0;
        for (; i < n;) {
            uint32_t code;
            size_t next = utf8_next(text, i, code);
            if (code == '\n') { end = i; next_start = next; break; }
            float w = char_width(code, scale);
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
        line.width = (int)std::ceil(used);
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
// y is the top of the line
static void draw_string(float x, float y, unsigned color, float scale, const std::string &text) {
    if (text.empty()) return;
    std::string shown;
    for (size_t i = 0; i < text.size();) {
        uint32_t code;
        size_t next = utf8_next(text, i, code);
        if (!invisible(code) && code != '\n') shown.append(text, i, next - i);
        i = next;
    }
    C2D_Text t;
    C2D_TextParse(&t, textbuf, shown.c_str());
    C2D_DrawText(&t, C2D_WithColor, x, y, 0.5f, FONT(scale), FONT(scale), color);
}
static void rect(float x, float y, float w, float h, unsigned color) { C2D_DrawRectSolid(x, y, 0.5f, w, h, color); }
static void draw_line_at(float x, float y, const Line &line, float scale, unsigned color) {
    for (const Run &r : line.runs) {
        unsigned c = r.style & ST_ITALIC ? theme.action : r.style & ST_CODE ? theme.accent : color;
        float w = (float)text_width(r.text, scale);
        draw_string(x, y, c, scale, r.text);
        if (r.style & ST_BOLD) draw_string(x + 0.7f, y, c, scale, r.text);
        if (r.style & ST_STRIKE) rect(x, y + 8, w, 1, c);
        x += w;
    }
}
void draw_line(int x, int y, const Line &line, float scale, unsigned color) { draw_line_at(x, y, line, scale, color); }
void draw_text(int x, int y, unsigned color, float scale, const std::string &text, int max_width) {
    std::string s = text.substr(0, text.find('\n'));
    if (!max_width || text_width(s, scale) <= max_width) { draw_string(x, y, color, scale, s); return; }
    std::vector<Line> one = wrap(s, nullptr, scale, max_width - 12, 1);
    if (one.empty()) return;
    s.clear();
    for (const Run &r : one[0].runs) s += r.text;
    draw_string(x, y, color, scale, s + "...");
}

// ---------------------------------------------------------------- files
bool read_file(const std::string &path, std::string &out, size_t max) {
    FILE *f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    out.clear();
    static const size_t CHUNK = 4096;
    char chunk[CHUNK];
    size_t n;
    while ((n = std::fread(chunk, 1, CHUNK, f)) > 0) {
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
    if (!ok) { std::remove(part.c_str()); return false; }
    std::remove(path.c_str());
    return !std::rename(part.c_str(), path.c_str());
}
void make_dir(const std::string &path) { mkdir(path.c_str(), 0777); }
static void walk(const std::string &path, long long &total, bool remove) {
    DIR *dir = opendir(path.c_str());
    if (!dir) return;
    std::vector<std::string> names;
    while (struct dirent *e = readdir(dir))
        if (std::strcmp(e->d_name, ".") && std::strcmp(e->d_name, "..")) names.push_back(e->d_name);
    closedir(dir);
    for (const std::string &name : names) {
        std::string full = path + "/" + name;
        struct stat st;
        if (stat(full.c_str(), &st)) continue;
        if (S_ISDIR(st.st_mode)) walk(full, total, remove);
        else { total += st.st_size; if (remove) std::remove(full.c_str()); }
    }
    if (remove) rmdir(path.c_str());
}
long long folder_size(const std::string &path) { long long t = 0; walk(path, t, false); return t; }
void remove_tree(const std::string &path) { long long t = 0; walk(path, t, true); }

// ---------------------------------------------------------------- threads
struct Queue {
    LightLock lock;
    LightSemaphore ready;
    std::deque<std::function<void()>> jobs;
    std::vector<Thread> threads;
    volatile bool stop = false;
    void add(std::function<void()> job, bool first = false) {
        LightLock_Lock(&lock);
        if (first) jobs.push_front(std::move(job)); else jobs.push_back(std::move(job));
        LightLock_Unlock(&lock);
        LightSemaphore_Release(&ready, 1);
    }
    static void serve(void *arg) {
        Queue *q = (Queue *)arg;
        for (;;) {
            LightSemaphore_Acquire(&q->ready, 1);
            if (q->stop) return;
            std::function<void()> job;
            LightLock_Lock(&q->lock);
            if (!q->jobs.empty()) { job = std::move(q->jobs.front()); q->jobs.pop_front(); }
            LightLock_Unlock(&q->lock);
            if (job) job();
        }
    }
    void start(int count) {
        LightLock_Init(&lock);
        LightSemaphore_Init(&ready, 0, 0x7FFF);
        s32 priority = 0x30;
        svcGetThreadPriority(&priority, CUR_THREAD_HANDLE);
        for (int i = 0; i < count; i++) {
            Thread t = threadCreate(serve, this, 96 * 1024, priority + 1, -2, false);   // TLS needs room
            if (t) threads.push_back(t);
        }
    }
    void end() {
        stop = true;
        LightSemaphore_Release(&ready, (int)threads.size());
        for (Thread t : threads) { threadJoin(t, 5000000000ULL); threadFree(t); }
        threads.clear();
    }
};
static Queue api_queue, picture_queue;
static LightLock posted_lock;
static std::deque<std::function<void()>> posted;
static int running;

void post(std::function<void()> fn) {
    LightLock_Lock(&posted_lock);
    posted.push_back(std::move(fn));
    LightLock_Unlock(&posted_lock);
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
        std::function<void()> fn;
        LightLock_Lock(&posted_lock);
        if (!posted.empty()) { fn = std::move(posted.front()); posted.pop_front(); }
        LightLock_Unlock(&posted_lock);
        if (!fn) break;
        fn();
    }
}

// ---------------------------------------------------------------- pictures
#define SIDE 64
struct Picture { C3D_Tex tex; bool ready = false, asked = false; unsigned used = 0; };
static std::map<std::string, Picture> pictures;
static unsigned frame_number;
static const Tex3DS_SubTexture whole = { SIDE, SIDE, 0.0f, 1.0f, 1.0f, 0.0f };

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
    return "https://characterai.io/i/80/static/avatars/" + clean + "?anim=0";
}
static void fetch_picture(const std::string &source) {      // on the picture thread
    bool local = !source.compare(0, 5, "sdmc:");
    std::string data, error, cached = DATA "/cache/pictures/" + hashed(source);
    Image image;
    if (local) {
        if (read_file(source, data, 4 * 1024 * 1024)) image = img_decode(data);
    } else if (read_file(cached, data, 1024 * 1024)) {
        image = img_decode(data);
    } else if (source.find("..") == std::string::npos && net_public(avatar_url(source), data, error)) {
        image = img_decode(data);
        if (image.ok()) write_file(cached, data);
    }
    if (image.ok()) image = img_square(image, SIDE);
    post([source, image]() {
        auto found = pictures.find(source);
        if (found == pictures.end() || !image.ok() || found->second.ready) return;
        Picture &p = found->second;
        if (!C3D_TexInit(&p.tex, SIDE, SIDE, GPU_RGBA8)) return;
        C3D_TexSetFilter(&p.tex, GPU_LINEAR, GPU_LINEAR);
        u32 *d = (u32 *)p.tex.data;
        for (u32 y = 0; y < SIDE; y++)
            for (u32 x = 0; x < SIDE; x++) {                 // the GPU reads 8x8 tiles in Morton order
                u32 m = (x & 1) | (y & 1) << 1 | (x & 2) << 1 | (y & 2) << 2 | (x & 4) << 2 | (y & 4) << 3;
                const uint8_t *s = &image.rgba[(y * SIDE + x) * 4];
                d[((y >> 3) * (SIDE >> 3) + (x >> 3)) * 64 + m] = (u32)s[0] << 24 | s[1] << 16 | s[2] << 8 | s[3];
            }
        C3D_TexFlush(&p.tex);
        p.ready = true;
    });
}
void draw_picture(const std::string &source, int x, int y, int side) {
    Picture &p = pictures[source];
    p.used = frame_number;
    if (p.ready) {
        C2D_Image image = { &p.tex, &whole };
        C2D_DrawImageAt(image, x, y, 0.5f, nullptr, (float)side / SIDE, (float)side / SIDE);
        return;
    }
    // a plain face while there is nothing to show
    rect(x, y, side, side, theme.theirs);
    C2D_DrawCircleSolid(x + side / 2, y + side * 0.38f, 0.5f, side * 0.18f, theme.dim);
    rect(x + side * 0.2f, y + side * 0.64f, side * 0.6f, side * 0.26f, theme.dim);
    if (!source.empty() && !p.asked) {
        p.asked = true;
        std::string copy = source;
        picture_queue.add([copy]() { fetch_picture(copy); }, true);
    }
}
static void drop_pictures(bool all) {                       // only between two frames, once the GPU is done
    if (!all && pictures.size() < 60) return;
    for (auto it = pictures.begin(); it != pictures.end();) {
        if (all || it->second.used + 120 < frame_number) {
            if (it->second.ready) C3D_TexDelete(&it->second.tex);
            it = pictures.erase(it);
        } else ++it;
    }
}
static bool forgetting;
void forget_pictures() { forgetting = true; }

// ---------------------------------------------------------------- keyboard: asked for now, shown between two frames
struct Ask { std::string title, initial; int max; bool multiline; std::function<void(const std::string &)> done; };
static std::unique_ptr<Ask> asked;

void ask(const std::string &title, const std::string &initial, int max, bool multiline,
         std::function<void(const std::string &)> done) {
    asked.reset(new Ask{ title, initial, std::min(max, 2000), multiline, done });
}
static void keyboard_step() {
    if (!asked) return;
    std::unique_ptr<Ask> a = std::move(asked);
    static char buffer[2000 * 4 + 1];
    SwkbdState kb;
    swkbdInit(&kb, SWKBD_TYPE_NORMAL, 2, a->max);
    swkbdSetHintText(&kb, a->title.substr(0, 60).c_str());
    swkbdSetInitialText(&kb, a->initial.c_str());
    u32 features = SWKBD_PREDICTIVE_INPUT | SWKBD_DARKEN_TOP_SCREEN;
    if (a->multiline) features |= SWKBD_MULTILINE;
    swkbdSetFeatures(&kb, features);
    buffer[0] = 0;
    if (swkbdInputText(&kb, buffer, sizeof buffer) == SWKBD_BUTTON_RIGHT && a->done) a->done(buffer);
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

#define CHOICE_H 26
#define LINE_H 15
struct Box { int x, y, w, h, list_y, first, shown; std::vector<Line> title; };
static Box popup_box() {                                     // on the touch screen
    Box b;
    b.w = 300;
    b.title = wrap(popup->title, nullptr, 0.95f, b.w - 24, 4);
    int head = 10 + (int)b.title.size() * LINE_H + 4;
    b.shown = std::min((int)popup->choices.size(), (232 - head - 6) / CHOICE_H);
    b.h = head + b.shown * CHOICE_H + 6;
    b.x = (W - b.w) / 2;
    b.y = (240 - b.h) / 2;
    b.list_y = b.y + head;
    b.first = std::max(0, std::min(popup->selected - b.shown / 2, (int)popup->choices.size() - b.shown));
    return b;
}
static void choose(int i) {
    std::unique_ptr<Popup> closing = std::move(popup);
    if (i >= 0 && i < (int)closing->choices.size() && closing->choices[i].fn) closing->choices[i].fn();
}
static void draw_popup() {
    Box b = popup_box();
    rect(0, 0, W, 240, C2D_Color32(0, 0, 0, 170));
    rect(b.x, b.y, b.w, b.h, theme.card);
    rect(b.x, b.y, b.w, 2, theme.accent);
    for (size_t i = 0; i < b.title.size(); i++)
        draw_line_at(b.x + 12, b.y + 7 + (int)i * LINE_H, b.title[i], 0.95f, theme.text);
    for (int k = 0; k < b.shown; k++) {
        int i = b.first + k, y = b.list_y + k * CHOICE_H;
        if (i == popup->selected) rect(b.x + 6, y, b.w - 12, CHOICE_H - 2, theme.select);
        const Choice &c = popup->choices[i];
        draw_text(b.x + 14, y + 4, c.danger ? theme.red : theme.text, 1.05f, c.label, b.w - 28);
    }
}

// ---------------------------------------------------------------- screens
static std::vector<ScreenPtr> roots, stack;
static std::vector<std::string> tab_names;
static int tab;
static bool leaving;
std::function<void()> corner_secret;
std::function<void()> every_frame;

void core_quit() { leaving = true; }
static int footer() { return ACTIONS + (stack.empty() && roots.size() > 1 ? TABS : 0); }
static int view() { return UPPER + 240 - footer(); }         // what both screens show of the column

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
// wrapping is slow on an old console: each text is wrapped once
static const std::vector<Line> &wrapped(const Item &i, float scale, int width) {
    static std::unordered_map<std::string, std::vector<Line>> known;
    std::string key = std::to_string(width) + '\0' + i.title + '\0' + std::string(i.styles.begin(), i.styles.end());
    auto found = known.find(key);
    if (found == known.end()) {
        if (known.size() > 500) known.clear();
        found = known.emplace(key, wrap(i.title, i.styles.empty() ? nullptr : &i.styles, scale, width)).first;
    }
    return found->second;
}
void Screen::layout() {
    int y = 4;
    for (Item &i : items) {
        i.lines.clear();
        i.y = y;
        switch (i.kind) {
        case Item::ROW: i.h = i.sub.empty() && !i.has_picture ? 30 : 42; break;
        case Item::BUTTON: i.h = 30; break;
        case Item::HEADER: i.h = 22; break;
        case Item::PROFILE: i.h = 106; break;
        case Item::TEXT:
            i.lines = wrapped(i, 1.0f, W - 28);
            i.h = (int)i.lines.size() * LINE_H + 8;
            break;
        case Item::BUBBLE:
            i.lines = wrapped(i, 1.0f, W - 66);
            i.h = std::max(1, (int)i.lines.size()) * LINE_H + 14;
            break;
        }
        y += i.h;
    }
    height = y + 4;
}
int Screen::max_scroll() const { return std::max(0, height - view()); }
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
    return it.y + it.h > s.scroll + 2 && it.y < s.scroll + view() - 2;
}
static void show_item(Screen &s, int i, bool down) {
    const Item &it = s.items[i];
    if (it.h > view()) s.scroll = down ? it.y - 4 : it.y + it.h - view() + 4;
    else if (it.y < s.scroll) s.scroll = it.y - 4;
    else if (it.y + it.h > s.scroll + view()) s.scroll = it.y + it.h - view() + 4;
}
static void clamp(Screen &s) { s.scroll = std::max(0.0f, std::min(s.scroll, (float)s.max_scroll())); }
static void edges(Screen &s) {
    if (s.scroll >= s.max_scroll() - 50) s.at_bottom();
    if (s.scroll <= 20) s.at_top();
}
static void move(Screen &s, int step) {
    int n = (int)s.items.size();
    bool down = step > 0;
    if (s.selected >= n) s.selected = -1;
    if (s.selected < 0 || !visible(s, s.selected)) {        // take up what is on screen
        for (int k = 0; k < n; k++) {
            int i = down ? k : n - 1 - k;
            if (s.items[i].selectable() && visible(s, i)) { s.selected = i; return; }
        }
    } else {
        const Item &it = s.items[s.selected];               // a tall one is read through first
        if (down && it.y + it.h > s.scroll + view() + 2) { s.scroll += 45; clamp(s); edges(s); return; }
        if (!down && it.y < s.scroll - 2) { s.scroll -= 45; clamp(s); edges(s); return; }
    }
    int i = s.selected < 0 ? (down ? 0 : n - 1) : s.selected + step;
    while (i >= 0 && i < n && !s.items[i].selectable()) i += step;
    if (i >= 0 && i < n && s.items[i].y < s.scroll + view() + 60 && s.items[i].y + s.items[i].h > s.scroll - 60) {
        s.selected = i;
        show_item(s, i, down);
    } else {
        s.scroll += step * 45;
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
static int item_at(const Screen &s, int at) {
    for (int i = 0; i < (int)s.items.size(); i++)
        if (at >= s.items[i].y && at < s.items[i].y + s.items[i].h) return i;
    return -1;
}

// ---- drawing
static const char *name_of(unsigned button) { return button == KEY_X ? "X" : button == KEY_Y ? "Y" : "SELECT"; }
struct Hit { int x, w; std::function<void()> fn; };
static std::vector<Hit> hits;                                 // the footer's buttons, for touch

static void centred(int ox, int y, unsigned color, float scale, const std::string &text, int width) {
    int w = std::min(text_width(text, scale), width);
    draw_text(ox + (W - w) / 2, y, color, scale, text, width);
}
static void draw_item(Screen &s, int index, int ox, int y) {
    Item &i = s.items[index];
    bool chosen = index == s.selected;
    switch (i.kind) {
    case Item::HEADER:
        draw_text(ox + 10, y + 4, theme.accent, 1.0f, i.title, W - 20);
        rect(ox + 10, y + 20, W - 20, 1, theme.accent);
        break;
    case Item::TEXT:
        if (chosen) rect(ox + 6, y, W - 12, i.h, theme.select);
        for (size_t k = 0; k < i.lines.size(); k++) {
            int ly = y + 4 + (int)k * LINE_H;
            if (ly > -LINE_H && ly < 240) draw_line_at(ox + 14, ly, i.lines[k], 1.0f, theme.text);
        }
        break;
    case Item::BUTTON:
        rect(ox + 40, y + 2, W - 80, i.h - 4, chosen ? theme.select : theme.card);
        if (chosen) rect(ox + 40, y + 2, 3, i.h - 4, theme.accent);
        centred(ox, y + 7, theme.text, 1.05f, i.title, W - 96);
        break;
    case Item::ROW: {
        rect(ox + 4, y + 2, W - 8, i.h - 3, chosen ? theme.select : theme.card);
        if (chosen) rect(ox + 4, y + 2, 3, i.h - 3, theme.accent);
        int x = ox + 12, right = ox + W - 12;
        if (i.has_picture) { draw_picture(i.picture, ox + 9, y + 3, 36); x = ox + 52; }
        if (i.checked) { draw_text(ox + W - 26, y + i.h / 2 - 8, theme.accent, 1.2f, "\xe2\x97\x8f"); right = ox + W - 32; }
        if (!i.value.empty()) {
            int w = std::min(text_width(i.value, 0.95f), 160);
            draw_text(right - w, y + i.h / 2 - 7, theme.dim, 0.95f, i.value, 160);
            right -= w + 8;
        }
        if (i.sub.empty()) draw_text(x, y + i.h / 2 - 7, theme.text, 1.05f, i.title, right - x);
        else {
            draw_text(x, y + 6, theme.text, 1.1f, i.title, right - x);
            draw_text(x, y + 24, theme.dim, 0.9f, i.sub, right - x);
        }
        break;
    }
    case Item::BUBBLE: {
        int widest = 14;
        for (const Line &l : i.lines) widest = std::max(widest, l.width);
        int w = widest + 16, x = ox + (i.me ? W - 6 - w : 36), h = i.h - 4;
        if (chosen) rect(x - 2, y, w + 4, h + 4, theme.accent);
        rect(x, y + 2, w, h, i.me ? theme.mine : theme.theirs);
        if (!i.me) draw_picture(i.picture, ox + 4, y + 2, 28);
        for (size_t k = 0; k < i.lines.size(); k++) {
            int ly = y + 7 + (int)k * LINE_H;
            if (ly > -LINE_H && ly < 240) draw_line_at(x + 8, ly, i.lines[k], 1.0f, theme.text);
        }
        break;
    }
    case Item::PROFILE:
        draw_picture(i.picture, ox + (W - 56) / 2, y + 4, 56);
        centred(ox, y + 66, theme.text, 1.25f, i.title, W - 20);
        centred(ox, y + 87, theme.dim, 0.9f, i.sub, W - 20);
        break;
    }
}
// the part of the column that falls between from and to on this screen; origin is where its line 0 would be
static void draw_column(Screen &s, int ox, int origin, int from, int to) {
    for (int i = 0; i < (int)s.items.size(); i++) {
        int y = origin + s.items[i].y;
        if (y + s.items[i].h <= from || y >= to) continue;
        draw_item(s, i, ox, y);
    }
}
static const unsigned white = C2D_Color32(255, 255, 255, 255), faint = C2D_Color32(190, 208, 235, 255);
static void draw_top() {
    ScreenPtr s = current();
    draw_column(*s, (TOP_W - W) / 2, BAR - (int)s->scroll, BAR, 240);
    if (s->items.empty()) {
        std::vector<Line> lines = wrap(s->loading ? "Loading..." : s->empty, nullptr, 1.1f, W - 20);
        for (size_t k = 0; k < lines.size(); k++)
            draw_line_at((TOP_W - lines[k].width) / 2, 90 + (int)k * 18, lines[k], 1.1f, theme.dim);
    }
    rect(0, 0, TOP_W, BAR, theme.bar);
    std::string title = stack.empty() ? (tab < (int)tab_names.size() ? tab_names[tab] : "") : s->title;
    draw_text(8, 3, white, 1.15f, title, TOP_W - 80);
    if (s->loading || jobs_running())
        for (int k = 0; k < 3; k++)
            C2D_DrawCircleSolid(TOP_W - 36 + k * 11, 11, 0.5f, (frame_number / 12) % 3 == (unsigned)k ? 4 : 2, white);
    if (frame_number < toast_until) {
        std::vector<Line> lines = wrap(toast_text, nullptr, 1.0f, TOP_W - 40, 3);
        int h = (int)lines.size() * LINE_H + 10, y = 236 - h;
        rect(10, y, TOP_W - 20, h, C2D_Color32(0, 0, 0, 230));
        for (size_t k = 0; k < lines.size(); k++) draw_line_at(20, y + 5 + (int)k * LINE_H, lines[k], 1.0f, white);
    }
}
static void draw_bottom() {
    ScreenPtr s = current();
    draw_column(*s, 0, -UPPER - (int)s->scroll, 0, 240 - footer());
    int y = 240 - footer();
    rect(0, y, W, footer(), theme.bar2);
    if (stack.empty() && roots.size() > 1) {
        int w = W / (int)roots.size();
        for (int t = 0; t < (int)tab_names.size(); t++) {
            if (t == tab) rect(t * w + 2, y, w - 4, 3, white);
            int tw = std::min(text_width(tab_names[t], 1.0f), w - 4);
            draw_text(t * w + (w - tw) / 2, y + 5, t == tab ? white : faint, 1.0f, tab_names[t], w - 4);
        }
    }
    hits.clear();
    int x = 6;
    for (const Action &a : s->actions()) {
        std::string label = std::string(name_of(a.button)) + " " + a.label;
        if (a.label.size() > 12) label = name_of(a.button) + std::string(" ") + a.label.substr(0, a.label.find(' '));
        int w = text_width(label, 0.95f);
        rect(x - 3, 240 - ACTIONS + 2, w + 6, ACTIONS - 4, theme.bar);
        draw_text(x, 240 - ACTIONS + 5, white, 0.95f, label);
        hits.push_back({ x - 3, w + 6, a.fn });
        x += w + 12;
    }
    if (!stack.empty()) draw_text(W - 6 - text_width("B Back", 0.95f), 240 - ACTIONS + 5, faint, 0.95f, "B Back");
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
    if (y >= 240 - footer()) {
        if (y < 240 - ACTIONS) { switch_tab(x * (int)roots.size() / W); return; }
        if (!stack.empty() && x > W - 56) { back(); return; }
        for (const Hit &h : hits)
            if (x >= h.x && x < h.x + h.w) { auto fn = h.fn; if (fn) fn(); return; }
        return;
    }
    if (stack.empty() && x < 36 && y < 30 && current()->title == "Me") {      // the hidden corner
        corner_taps = frame_number - corner_last < 60 ? corner_taps + 1 : 1;
        corner_last = frame_number;
        if (corner_taps >= 5 && corner_secret) { corner_taps = 0; corner_secret(); }
        return;
    }
    ScreenPtr s = current();
    int i = item_at(*s, y + UPPER + (int)s->scroll);
    if (i >= 0) activate(s, i, s->items[i].kind == Item::BUBBLE);
}
static void touch_step(u32 keys) {
    bool down = keys & KEY_TOUCH;
    if (down) {
        touchPosition p;
        hidTouchRead(&p);
        touch.x = p.px;
        touch.y = p.py;
    }
    ScreenPtr s = current();
    static int last_y;
    if (down && !touch.down) {
        touch.x0 = touch.x;
        touch.y0 = touch.y;
        touch.since = frame_number;
        touch.moved = touch.held = false;
        touch.speed = 0;
    } else if (down) {
        if (!touch.moved && (std::abs(touch.x - touch.x0) > 7 || std::abs(touch.y - touch.y0) > 7)) {
            touch.moved = true;
            last_y = touch.y;
        }
        if (touch.moved && !popup) {
            touch.speed = (float)(last_y - touch.y);
            s->scroll += touch.speed;
            clamp(*s);
            last_y = touch.y;
            edges(*s);
        } else if (!touch.held && !popup && frame_number - touch.since > 30 && touch.y < 240 - footer()) {
            touch.held = true;                               // long press: the item's menu
            int i = item_at(*s, touch.y + UPPER + (int)s->scroll);
            if (i >= 0) activate(s, i, true);
        }
    } else if (touch.down) {
        touch.down = false;
        if (!touch.moved && !touch.held) tap(touch.x0, touch.y0);
        return;
    } else if (std::fabs(touch.speed) > 0.5f && !popup) {    // glide on after a flick
        s->scroll += touch.speed;
        touch.speed *= 0.92f;
        clamp(*s);
        edges(*s);
    }
    touch.down = down;
}
static void pad_step() {
    u32 pressed = hidKeysDown(), held = hidKeysHeld(), repeated = hidKeysDownRepeat();
    if (popup) {
        int n = (int)popup->choices.size();
        if (repeated & KEY_DUP) popup->selected = (popup->selected + n - 1) % n;
        if (repeated & KEY_DDOWN) popup->selected = (popup->selected + 1) % n;
        if (pressed & KEY_B) popup.reset();
        else if (pressed & KEY_A) choose(popup->selected);
        return;
    }
    if (pressed & KEY_START) { confirm("Quit OldChat?", "Quit", []() { core_quit(); }); return; }
    ScreenPtr s = current();
    if (stack.empty() && (pressed & (KEY_L | KEY_R))) {
        int n = (int)roots.size();
        switch_tab((tab + ((pressed & KEY_R) ? 1 : n - 1)) % n);
        return;
    }
    if (!stack.empty()) {
        if (held & KEY_L) { s->scroll -= 14; clamp(*s); edges(*s); }
        if (held & KEY_R) { s->scroll += 14; clamp(*s); edges(*s); }
    }
    circlePosition circle;
    hidCircleRead(&circle);
    if (circle.dy > 40 || circle.dy < -40) { s->scroll -= circle.dy / 14.0f; clamp(*s); edges(*s); }
    if (repeated & KEY_DUP) move(*s, -1);
    if (repeated & KEY_DDOWN) move(*s, 1);
    if (pressed & KEY_B) { back(); return; }
    if (pressed & KEY_A) {
        if (s->selected >= 0 && s->selected < (int)s->items.size() && visible(*s, s->selected))
            activate(s, s->selected, s->items[s->selected].kind == Item::BUBBLE);
        else move(*s, 1);
        return;
    }
    for (u32 button : { KEY_X, KEY_Y, KEY_SELECT }) {
        if (!(pressed & button)) continue;
        for (const Action &a : s->actions())
            if (a.button == button) { auto fn = a.fn; fn(); return; }
        // SELECT on a selected row opens that row's menu when the screen has no menu of its own
        if (button == KEY_SELECT && s->selected >= 0) activate(s, s->selected, true);
        return;
    }
}

// ---------------------------------------------------------------- the loop
static C3D_RenderTarget *top, *bottom;
void core_start() {
    gfxInitDefault();
    romfsInit();
    C3D_Init(C3D_DEFAULT_CMDBUF_SIZE);
    C2D_Init(C2D_DEFAULT_MAX_OBJECTS * 2);
    C2D_Prepare();
    top = C2D_CreateScreenTarget(GFX_TOP, GFX_LEFT);
    bottom = C2D_CreateScreenTarget(GFX_BOTTOM, GFX_LEFT);
    textbuf = C2D_TextBufNew(12000);
    fontEnsureMapped();
    unit = 30.0f / fontGetGlyphInfo(fontGetSystemFont())->cellHeight;
    hidSetRepeatParameters(20, 6);
    set_dark(true);
    make_dir("sdmc:/3ds");
    make_dir(DATA);
    make_dir(DATA "/pictures");
    make_dir(DATA "/cache");
    make_dir(DATA "/cache/pictures");
    LightLock_Init(&posted_lock);
    api_queue.start(2);
    picture_queue.start(1);
}
void core_loop() {
    while (!leaving && aptMainLoop()) {
        frame_number++;
        if (every_frame) every_frame();
        run_posted();
        hidScanInput();
        pad_step();
        touch_step(hidKeysHeld());
        keyboard_step();

        C3D_FrameBegin(C3D_FRAME_SYNCDRAW);                  // waits until the GPU has finished the last one
        if (forgetting) { drop_pictures(true); forgetting = false; }
        else drop_pictures(false);
        C2D_TextBufClear(textbuf);
        C2D_TargetClear(top, theme.bg);
        C2D_SceneBegin(top);
        draw_top();
        C2D_TargetClear(bottom, theme.bg);
        C2D_SceneBegin(bottom);
        draw_bottom();
        if (popup) draw_popup();
        C3D_FrameEnd(0);
    }
    net_cancel = 1;
    api_queue.end();
    picture_queue.end();
    drop_pictures(true);
    net_stop();
    C2D_TextBufDelete(textbuf);
    C2D_Fini();
    C3D_Fini();
    romfsExit();
    gfxExit();
}
