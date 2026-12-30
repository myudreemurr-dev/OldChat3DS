// OldChat for Nintendo 3DS: an unofficial Character.AI client. First version: chats and messages.
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <vector>
#include <sys/stat.h>
#include <3ds.h>
#include <citro2d.h>
#include "json.hpp"
#include "net.h"
extern "C" {
#include "md.h"
}

#define API "https://neo.character.ai/"
#define HOME_DIR "sdmc:/3ds/OldChat"
#define TOKEN_FILE HOME_DIR "/token.txt"
#define ROW 40
#define TEXT_SCALE 0.5f
#define LINE 16

static const u32 BACK = C2D_Color32(18, 19, 24, 255), PANEL = C2D_Color32(32, 34, 42, 255),
                 CHOSEN = C2D_Color32(58, 80, 130, 255), WHITE = C2D_Color32(235, 236, 240, 255),
                 GREY = C2D_Color32(145, 150, 165, 255), ACCENT = C2D_Color32(110, 160, 255, 255);

// ---------------------------------------------------------------- text
static C2D_TextBuf textbuf;
static float unit;                                       // 30 / cell height, as citro2d scales the system font

static void draw(const std::string &s, float x, float y, float scale, u32 color) {
    C2D_Text t;
    C2D_TextParse(&t, textbuf, s.c_str());
    C2D_DrawText(&t, C2D_WithColor, x, y, 0.5f, scale, scale, color);
}
static size_t utf8_next(const std::string &s, size_t i, uint32_t &c) {
    ssize_t n = decode_utf8(&c, (const uint8_t *)s.c_str() + i);
    if (n <= 0) { c = '?'; n = 1; }
    return i + n;
}
static float advance(uint32_t c, float scale) {
    int glyph = fontGlyphIndexFromCodePoint(NULL, c);
    return fontGetCharWidthInfo(NULL, glyph)->charWidth * scale * unit;
}
struct Piece { std::string bytes; uint8_t style; float width; };

// wraps a message, keeping *actions* and **bold** as pieces of their own colour
struct Run { float x; std::string text; uint8_t style; };
typedef std::vector<Run> Row;
static std::vector<Row> wrap(const std::string &raw, float width) {
    std::vector<uint16_t> in;
    for (size_t i = 0; i < raw.size();) {
        uint32_t c;
        i = utf8_next(raw, i, c);
        if (c < 0x10000) in.push_back(c);
        else { in.push_back(0xD800 + ((c - 0x10000) >> 10)); in.push_back(0xDC00 + ((c - 0x10000) & 0x3FF)); }
    }
    std::vector<uint16_t> out(in.size() + 1);
    std::vector<uint8_t> style(in.size() + 1);
    size_t n = in.empty() ? 0 : md_parse(in.data(), in.size(), out.data(), style.data());

    std::vector<Piece> line;
    std::vector<Row> rows;
    float used = 0;
    auto flush = [&](size_t count) {                     // the first count characters become a row
        Row row;
        float x = 0;
        for (size_t i = 0; i < count; i++) {
            if (row.empty() || row.back().style != line[i].style) row.push_back({ x, "", line[i].style });
            row.back().text += line[i].bytes;
            x += line[i].width;
        }
        rows.push_back(row);
        line.erase(line.begin(), line.begin() + count);
        used = 0;
        for (auto &p : line) used += p.width;
    };
    for (size_t i = 0; i < n; i++) {
        uint32_t c = out[i];
        uint8_t st = style[i];
        if (c >= 0xD800 && c < 0xDC00 && i + 1 < n) c = 0x10000 + ((c - 0xD800) << 10) + (out[++i] - 0xDC00);
        if (c == '\n') { flush(line.size()); continue; }
        if (c < 32) continue;
        uint8_t bytes[5] = { 0 };
        ssize_t k = encode_utf8(bytes, c);
        if (k <= 0) continue;
        Piece p = { std::string((char *)bytes, k), st, advance(c, TEXT_SCALE) };
        if (used + p.width > width && !line.empty()) {
            size_t cut = line.size();
            while (cut > 0 && line[cut - 1].bytes != " ") cut--;
            flush(cut ? cut : line.size());
        }
        line.push_back(p);
        used += p.width;
    }
    if (!line.empty() || rows.empty()) flush(line.size());
    return rows;
}
static std::string one_line(const std::string &raw, float width) {
    std::vector<Row> rows = wrap(raw.substr(0, 300), width);
    std::string s;
    for (auto &r : rows[0]) s += r.text;
    return rows.size() > 1 ? s + "..." : s;
}
static void draw_row(const Row &row, float x, float y, bool me) {
    for (auto &r : row)
        draw(r.text, x + r.x, y, TEXT_SCALE, r.style & MD_ITALIC ? GREY : r.style & MD_BOLD ? ACCENT :
             me ? C2D_Color32(190, 215, 255, 255) : WHITE);
}

// ---------------------------------------------------------------- the network thread: one job at a time
static LightEvent wake;
static LightLock lock;
static std::function<void()> job, after;
static volatile bool busy, finished, quitting;
static void worker(void *) {
    for (;;) {
        LightEvent_Wait(&wake);
        if (quitting) return;
        job();
        finished = true;
    }
}
static void run(std::function<void()> work, std::function<void()> then) {
    if (busy) return;
    busy = true;
    finished = false;
    net_cancel = 0;
    job = work;
    after = then;
    LightEvent_Signal(&wake);
}

// ---------------------------------------------------------------- state
struct Chat { std::string id, character, name, last; };
struct Msg { std::string turn, text; bool me; };
enum { SETUP, CHATS, CHAT };
static int screen = SETUP;
static std::string account, status;
static std::vector<Chat> chats;
static std::vector<Msg> messages;
static std::string chats_next, turns_next, pending, streamed;
static bool streaming, streamed_new;
static int chosen;
static float list_scroll, up;                            // up: pixels scrolled above the newest message
static std::vector<std::pair<Row, bool>> lines;          // the open chat, wrapped
static Chat current;

static Json api(const char *method, const std::string &url, const Json *body, std::string &error) {
    std::string out;
    if (!net_call(method, url, body ? body->dump() : "", out, error)) return Json();
    Json j = Json::parse(out);
    if (j.is_null()) error = "Unexpected answer.";
    return j;
}
static void relayout() {
    lines.clear();
    for (const Msg &m : messages) {
        Row who;
        who.push_back({ 0, m.me ? "You" : current.name, (uint8_t)0 });
        lines.push_back({ who, true });
        for (Row &r : wrap(m.text, 384)) lines.push_back({ r, false });
        lines.push_back({ Row(), false });
    }
}

// ---------------------------------------------------------------- loading
static void load_chats(bool more) {
    if (more && chats_next.empty()) return;
    std::string url = API "chats/recent/?include_restricted=true";
    if (more) url += "&next_token=" + net_escape(chats_next);
    static Json result;
    static std::string error;
    status = "Loading chats...";
    run([url]() { error.clear(); result = api("GET", url, nullptr, error); },
        [more]() {
            status = error;
            if (result.is_null()) return;
            if (!more) { chats.clear(); chosen = 0; list_scroll = 0; }
            size_t before = chats.size();
            for (const Json &c : result["chats"].a) {
                std::string id = c["chat_id"].str();
                if (std::any_of(chats.begin(), chats.end(), [&](const Chat &o) { return o.id == id; })) continue;
                chats.push_back({ id, c["character_id"].str(), c["character_name"].str(),
                                  c["preview_turns"].at(0)["candidates"].at(0)["raw_content"].str() });
            }
            std::string next = result["meta"]["next_token"].str();
            chats_next = chats.size() == before || next == chats_next ? "" : next;
            result = Json();
            if (chats.empty()) status = "No recent chats yet.";
        });
}
static Msg read_turn(const Json &turn) {
    std::string primary = turn["primary_candidate_id"].str();
    Json shown = turn["candidates"].a.empty() ? Json() : turn["candidates"].a.back();
    for (const Json &c : turn["candidates"].a)
        if (c["candidate_id"].str() == primary) shown = c;
    return { turn["turn_key"]["turn_id"].str(), shown["raw_content"].str(), turn["author"]["is_human"].truth() };
}
static void load_turns(bool older) {
    if (older && turns_next.empty()) return;
    std::string url = API "turns/" + current.id + "/";
    if (older) url += "?next_token=" + net_escape(turns_next);
    static Json result;
    static std::string error;
    status = older ? "Loading older messages..." : "Loading...";
    run([url]() { error.clear(); result = api("GET", url, nullptr, error); },
        [older]() {
            status = error;
            if (result.is_null()) return;
            std::vector<Msg> page;
            for (const Json &t : result["turns"].a) page.insert(page.begin(), read_turn(t));   // newest first
            turns_next = page.empty() ? "" : result["meta"]["next_token"].str();
            if (older) messages.insert(messages.begin(), page.begin(), page.end());
            else { messages = page; up = 0; }
            result = Json();
            relayout();
        });
}
static Json notes() {
    Json n = Json::object();
    for (const char *k : { "bad_memory", "boring", "ends_chat_early", "funny", "helpful", "inaccurate", "interesting",
                           "long", "not_bad_memory", "not_boring", "not_ends_chat_early", "not_funny", "not_helpful",
                           "not_inaccurate", "not_interesting", "not_long", "not_out_of_character", "not_repetitive",
                           "not_short", "out_of_character", "repetitive", "short" })
        n.set(k, 0);
    return n;
}
static Json obj(std::initializer_list<std::pair<const char *, Json>> fields) {
    Json j = Json::object();
    for (auto &f : fields) j.set(f.first, f.second);
    return j;
}
// sends text, or asks the character to go on when it is empty
static void send_text(const std::string &text) {
    std::string cand = net_uuid(), turn = net_uuid();
    Json cmd;
    if (text.empty())
        cmd = obj({ { "command", "generate_turn" }, { "origin_id", "web-next" }, { "request_id", net_uuid() },
                    { "payload", obj({ { "chat_type", "TYPE_ONE_ON_ONE" }, { "chat_id", current.id },
                                       { "character_id", current.character } }) } });
    else {
        Json candidates = Json::array();
        candidates.add(obj({ { "candidate_id", cand }, { "raw_content", text } }));
        Json t = obj({ { "author", obj({ { "author_id", account }, { "is_human", true }, { "name", "" } }) },
                       { "candidates", candidates }, { "primary_candidate_id", cand },
                       { "turn_key", obj({ { "chat_id", current.id }, { "turn_id", turn } }) } });
        cmd = obj({ { "command", "create_and_generate_turn" }, { "origin_id", "web-next" }, { "request_id", net_uuid() },
                    { "payload", obj({ { "character_id", current.character }, { "num_candidates", 1 },
                                       { "previous_annotations", notes() }, { "selected_language", "" },
                                       { "tts_enabled", false }, { "user_name", "" }, { "turn", t } }) } });
        messages.push_back({ turn, text, true });
    }
    messages.push_back({ "", "...", false });
    up = 0;
    relayout();
    streaming = true;
    streamed_new = false;
    status = "Waiting for the answer...";
    static bool ok;
    static std::string error;
    std::string json = cmd.dump();
    run([json]() {
            error.clear();
            std::string why;
            ok = net_command(json, [&why](const std::string &raw) {
                Json reply = Json::parse(raw);
                std::string name = reply["command"].str();
                if (name == "neo_error") { why = "Character.AI: " + reply["comment"].str(); return -1; }
                if (name == "filter_user_input_self_harm") {
                    why = "Blocked by the safety filter. If you are struggling, please talk to someone: "
                          "988 in the US, 3114 in France.";
                    return -1;
                }
                if (name != "add_turn" && name != "update_turn") return 0;
                const Json &t = reply["turn"];
                if (t.is_null() || t["author"]["is_human"].truth()) return 0;
                Msg m = read_turn(t);
                LightLock_Lock(&lock);
                streamed = m.text;
                streamed_new = true;
                LightLock_Unlock(&lock);
                const Json &c = t["candidates"].a.empty() ? Json::none() : t["candidates"].a.back();
                return c["is_final"].truth() ? 1 : 0;
            }, error);
            if (!why.empty()) error = why;
        },
        [text]() {
            streaming = false;
            status = ok ? "" : error;
            pending = ok ? "" : text;                    // kept, to try again
            if (!ok) {
                if (!messages.empty() && !messages.back().me) messages.pop_back();
                if (!text.empty() && !messages.empty()) messages.pop_back();
                relayout();
            }
        });
}
static void sign_in(const std::string &token) {
    net_set_token(token);
    static Json result;
    static std::string error;
    status = "Checking the token...";
    run([]() { error.clear(); result = api("GET", "https://plus.character.ai/chat/user/", nullptr, error); },
        [token]() {
            account = result["user"]["user"]["id"].str();
            result = Json();
            if (account.empty() || account == "0") {
                status = error.empty() ? "Account not found: is the token right?" : error;
                return;
            }
            FILE *f = fopen(TOKEN_FILE, "wb");
            if (f) { fputs(token.c_str(), f); fclose(f); }
            screen = CHATS;
            load_chats(false);
        });
}
static std::string clean(const std::string &s) {
    size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
    std::string t = a == std::string::npos ? "" : s.substr(a, b - a + 1);
    return t.compare(0, 6, "Token ") ? t : t.substr(6);
}
static std::string read_token() {
    char buffer[256] = { 0 };
    FILE *f = fopen(TOKEN_FILE, "rb");
    if (!f) return "";
    size_t n = fread(buffer, 1, sizeof buffer - 1, f);
    fclose(f);
    buffer[n] = 0;
    return clean(buffer);
}
// the system keyboard; false if cancelled
static bool ask(const char *hint, const std::string &start, int max, std::string &out) {
    static char buffer[4096];
    SwkbdState kb;
    swkbdInit(&kb, SWKBD_TYPE_NORMAL, 2, max);
    swkbdSetHintText(&kb, hint);
    swkbdSetInitialText(&kb, start.c_str());
    swkbdSetFeatures(&kb, SWKBD_MULTILINE | SWKBD_PREDICTIVE_INPUT | SWKBD_DARKEN_TOP_SCREEN);
    if (swkbdInputText(&kb, buffer, sizeof buffer) != SWKBD_BUTTON_RIGHT) return false;
    out = buffer;
    return true;
}

// ---------------------------------------------------------------- input
static void open_chosen() {
    if (chosen < 0 || chosen >= (int)chats.size() || busy) return;
    current = chats[chosen];
    messages.clear();
    lines.clear();
    turns_next.clear();
    pending.clear();
    up = 0;
    screen = CHAT;
    load_turns(false);
}
static void input() {
    u32 down = hidKeysDown(), held = hidKeysHeld(), released = hidKeysUp();
    touchPosition touch;
    hidTouchRead(&touch);
    static int start_y, last_y;
    static bool dragged;
    if (down & KEY_TOUCH) { start_y = last_y = touch.py; dragged = false; }
    int move = 0;
    if ((held & KEY_TOUCH) && !(down & KEY_TOUCH)) {
        move = touch.py - last_y;
        last_y = touch.py;
        if (abs(touch.py - start_y) > 8) dragged = true;
    }
    bool tap = (released & KEY_TOUCH) && !dragged;

    if (screen == SETUP) {
        if ((down & KEY_A || tap) && !busy) {
            std::string typed = read_token();
            if (typed.empty() || down & KEY_A) {
                std::string out;
                if (!ask("Character.AI token", typed, 200, out)) return;
                typed = clean(out);
            }
            if (!typed.empty()) sign_in(typed);
        }
    } else if (screen == CHATS) {
        float max = std::max(0, (int)chats.size() * ROW - 240);
        u32 repeat = hidKeysDownRepeat();
        if ((repeat & (KEY_DOWN | KEY_UP)) && !chats.empty()) {
            chosen = std::max(0, std::min((int)chats.size() - 1, chosen + (repeat & KEY_DOWN ? 1 : -1)));
            list_scroll = std::max((float)(chosen * ROW + ROW - 240), std::min(list_scroll, (float)(chosen * ROW)));
        }
        list_scroll = std::max(0.f, std::min(max, list_scroll - move));
        if (tap) {
            int i = (int)(list_scroll + last_y) / ROW;
            if (i < (int)chats.size()) { chosen = i; open_chosen(); }
        }
        if (down & KEY_A) open_chosen();
        if (down & KEY_X && !busy) load_chats(false);
        if (down & KEY_Y && !busy) { screen = SETUP; status = ""; }
        bool bottom = !chats.empty() && (chosen == (int)chats.size() - 1 || list_scroll >= max);
        if (bottom && !busy && status.empty() && (down || move)) load_chats(true);
    } else {
        float max = std::max(0, (int)lines.size() * LINE - 222);
        circlePosition pad;
        hidCircleRead(&pad);
        if (held & KEY_DUP) up += 5;
        if (held & KEY_DDOWN) up -= 5;
        if (abs(pad.dy) > 30) up += pad.dy / 20;
        up += move;
        up = std::max(0.f, std::min(max, up));
        if (tap) {
            if (last_y >= 50 && last_y < 100) down |= KEY_A;
            else if (last_y >= 110 && last_y < 160) down |= KEY_Y;
            else if (last_y >= 170 && last_y < 220) down |= KEY_B;
        }
        if (down & KEY_B) {
            if (busy) net_cancel = 1;
            else { screen = CHATS; status = ""; }
        } else if (!busy) {
            std::string out;
            if (down & KEY_A && ask("Message", pending, 1000, out) && !clean(out).empty()) send_text(clean(out));
            else if (down & KEY_Y) send_text("");
            else if (up >= max && (held & (KEY_DUP | KEY_CPAD_UP) || move > 0) && status.empty()) {
                load_turns(true);
            }
        }
    }
}

// ---------------------------------------------------------------- drawing
static void paragraph(const std::string &s, float x, float y, float width, int most) {
    for (Row &r : wrap(s, width)) {
        if (most-- <= 0) break;
        draw_row(r, x, y, false);
        y += LINE;
    }
}
static void button(const char *label, float y) {
    C2D_DrawRectSolid(30, y, 0, 260, 50, PANEL);
    draw(label, 45, y + 16, 0.6f, WHITE);
}
static void draw_top() {
    if (screen == SETUP) {
        draw("OldChat", 16, 12, 1.0f, ACCENT);
        paragraph("Put your Character.AI token in the file 3ds/OldChat/token.txt on the SD card and tap the bottom "
                  "screen, or press A to type it.", 16, 60, 368, 4);
        paragraph("Unofficial client. In this first version the token is stored unencrypted on the SD card.",
                  16, 140, 368, 3);
        paragraph(status, 16, 196, 368, 2);
    } else if (screen == CHATS) {
        draw("OldChat", 16, 12, 0.9f, ACCENT);
        if (chosen < (int)chats.size()) {
            draw(one_line(chats[chosen].name, 300), 16, 50, 0.7f, WHITE);
            paragraph(chats[chosen].last, 16, 78, 368, 6);
        }
        paragraph(status, 16, 186, 368, 2);
        draw("A open   X reload   Y token   START quit", 16, 220, 0.45f, GREY);
    } else {
        float y = 222 - (float)lines.size() * LINE + up;
        if (y > 22 && up <= 0) y = 22;
        for (auto &l : lines) {
            if (y > 6 && y < 240) {
                if (l.second && !l.first.empty()) draw(l.first[0].text, 8, y, TEXT_SCALE, ACCENT);
                else draw_row(l.first, 8, y, false);
            }
            y += LINE;
        }
        C2D_DrawRectSolid(0, 0, 0.6f, 400, 20, PANEL);
        C2D_Text t;
        std::string title = one_line(current.name, 380);
        C2D_TextParse(&t, textbuf, title.c_str());
        C2D_DrawText(&t, C2D_WithColor, 8, 2, 0.7f, 0.55f, 0.55f, WHITE);
    }
}
static void draw_bottom() {
    if (screen == CHATS) {
        for (int i = (int)list_scroll / ROW; i < (int)chats.size() && i * ROW - list_scroll < 240; i++) {
            float y = i * ROW - list_scroll;
            C2D_DrawRectSolid(2, y + 2, 0, 316, ROW - 4, i == chosen ? CHOSEN : PANEL);
            draw(one_line(chats[i].name, 280), 10, y + 4, 0.55f, WHITE);
            draw(one_line(chats[i].last, 290), 10, y + 21, 0.42f, GREY);
        }
    } else if (screen == CHAT) {
        paragraph(status, 12, 8, 296, 2);
        button("A   Write a message", 50);
        button("Y   Let the character go on", 110);
        button(busy ? "B   Cancel" : "B   Back to the chats", 170);
    } else {
        draw("A: type the token", 30, 90, 0.6f, WHITE);
        draw("Tap: use token.txt if there is one", 30, 120, 0.5f, GREY);
    }
}

int main() {
    gfxInitDefault();
    romfsInit();
    C3D_Init(C3D_DEFAULT_CMDBUF_SIZE);
    C2D_Init(C2D_DEFAULT_MAX_OBJECTS);
    C2D_Prepare();
    C3D_RenderTarget *top = C2D_CreateScreenTarget(GFX_TOP, GFX_LEFT);
    C3D_RenderTarget *bottom = C2D_CreateScreenTarget(GFX_BOTTOM, GFX_LEFT);
    textbuf = C2D_TextBufNew(8192);
    fontEnsureMapped();
    unit = 30.0f / fontGetGlyphInfo(fontGetSystemFont())->cellHeight;
    hidSetRepeatParameters(20, 6);
    mkdir("sdmc:/3ds", 0777);
    mkdir(HOME_DIR, 0777);

    bool online = net_start();
    LightEvent_Init(&wake, RESET_ONESHOT);
    LightLock_Init(&lock);
    s32 priority = 0x30;
    svcGetThreadPriority(&priority, CUR_THREAD_HANDLE);
    Thread thread = threadCreate(worker, NULL, 128 * 1024, priority + 1, -2, false);
    if (!online) status = "The network could not start.";
    else if (!read_token().empty()) sign_in(read_token());

    while (aptMainLoop()) {
        hidScanInput();
        if (hidKeysDown() & KEY_START) break;
        if (streaming) {
            LightLock_Lock(&lock);
            bool fresh = streamed_new;
            std::string text = streamed;
            streamed_new = false;
            LightLock_Unlock(&lock);
            if (fresh && !messages.empty()) { messages.back().text = text; relayout(); }
        }
        if (busy && finished) {
            busy = false;
            auto then = after;
            then();
        }
        if (online) input();

        C2D_TextBufClear(textbuf);
        C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
        C2D_TargetClear(top, BACK);
        C2D_SceneBegin(top);
        draw_top();
        C2D_TargetClear(bottom, BACK);
        C2D_SceneBegin(bottom);
        draw_bottom();
        C3D_FrameEnd(0);
    }

    quitting = true;
    net_cancel = 1;
    LightEvent_Signal(&wake);
    threadJoin(thread, U64_MAX);
    threadFree(thread);
    if (online) net_stop();
    C2D_TextBufDelete(textbuf);
    C2D_Fini();
    C3D_Fini();
    romfsExit();
    gfxExit();
    return 0;
}
