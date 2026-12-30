/* OldChat for the Nintendo 3DS: an unofficial Character.AI client. */
#include <cctype>
#include <cstdio>
#include <cstring>
#include <3ds.h>
#include "app.h"
#include "net.h"

u32 __stacksize__ = 0x20000;

// ---------------------------------------------------------------- the token
// Kept encrypted with a key only this console has, so a copied SD card does not give it away.
// Software running on this console could still decrypt it.
static bool crypt(const std::string &in, std::string &out, const u8 *iv, bool encrypt) {
    u8 *src = (u8 *)linearAlloc(in.size()), *dst = (u8 *)linearAlloc(in.size());
    u8 counter[16];
    std::memcpy(counter, iv, 16);
    bool ok = src && dst;
    if (ok) {
        std::memcpy(src, in.data(), in.size());
        ok = R_SUCCEEDED(PS_EncryptDecryptAes(in.size(), src, dst, encrypt ? PS_ALGORITHM_CTR_ENC : PS_ALGORITHM_CTR_DEC,
                                              PS_KEYSLOT_0D, counter));
        if (ok) out.assign((const char *)dst, in.size());
    }
    if (src) linearFree(src);
    if (dst) linearFree(dst);
    return ok;
}
// file = 16 bytes of IV, then the encrypted "OC3D" + token, padded to a multiple of 16
static std::string unlock(const std::string &file) {
    std::string plain;
    if (file.size() < 32 || file.size() > 400 || file.size() % 16) return "";
    if (!crypt(file.substr(16), plain, (const u8 *)file.data(), false) || plain.compare(0, 4, "OC3D")) return "";
    return plain.substr(4, plain.find('\0', 4) - 4);
}
static bool keep_token(const std::string &token) {
    std::string plain = "OC3D" + token, sealed;
    plain.resize((plain.size() + 16) / 16 * 16, '\0');
    u8 iv[16];
    if (R_FAILED(PS_GenerateRandomBytes(iv, sizeof iv)) || !crypt(plain, sealed, iv, true) || sealed == plain) return false;
    std::string file((const char *)iv, 16), back;
    file += sealed;
    return write_file(DATA "/token.bin", file) && read_file(DATA "/token.bin", back, 1000) && unlock(back) == token;
}
// "Token abc123" or "abc123" -> "abc123", else ""
static std::string clean(std::string t) {
    if (!t.compare(0, 3, "\xef\xbb\xbf")) t = t.substr(3);      // Notepad's mark
    t = trim(t);
    if (!t.compare(0, 6, "Token ")) t = trim(t.substr(6));
    if (t.empty() || t.size() > 190) return "";
    for (char c : t) if (!std::isalnum((unsigned char)c)) return "";
    return t;
}
static std::string stored_token() {
    std::string text;
    if (read_file(DATA "/token.txt", text, 1000)) {          // typed on a PC, or left by 1.0
        std::string token = clean(text);
        if (!token.empty()) {
            if (keep_token(token)) remove(DATA "/token.txt");
            return token;
        }
    }
    return read_file(DATA "/token.bin", text, 1000) ? unlock(text) : "";
}

// ---------------------------------------------------------------- screens
void show_main(int tab) {
    set_tabs({ chats_screen(), for_you_screen(), discover_screen(), me_screen() },
             { "Chats", "For You", "Discover", "Me" }, tab);
}
// checks the token against the account before keeping it
static void sign_in(const std::string &text, bool changing) {
    std::string token = clean(text);
    if (token.empty()) { notice("That does not look like a token (letters and digits only)."); return; }
    net_set_token(token);
    toast("Checking the token...");
    std::string before = stored_token();
    fetch("https://plus.character.ai/chat/user/", [token, before, changing](const Json &j, const std::string &error) {
        std::string id = j["user"]["user"]["id"].str();
        if (id.empty() || id == "0") {
            net_set_token(before);
            notice(error.empty() ? "Account not found: is the token right?" : error);
            return;
        }
        account = id;
        write_file(DATA "/account.txt", id);
        if (!keep_token(token)) toast("The token could not be stored: it will be asked again.");
        show_main(changing ? 3 : 0);
    });
}
struct TokenScreen : Screen {
    bool changing = false;
    void build() override {
        header("Your Character.AI token");
        text("OldChat needs your token. Put it in the file 3ds/OldChat/token.txt on the SD card and press Y, or press X "
             "and type it.");
        text("The token gives access to your account. Never share it. It is only sent to Character.AI and is kept "
             "encrypted on this console.");
    }
    std::vector<Action> actions() override {
        bool change = changing;
        return { { KEY_X, "Type the token", [change]() {
                      ask("Character.AI token", "", 190, false, [change](const std::string &t) { sign_in(t, change); });
                  } },
                 { KEY_Y, "Read token.txt", [change]() {
                      std::string text;
                      if (read_file(DATA "/token.txt", text, 1000)) {
                          sign_in(text, change);
                          return;
                      }
                      notice("No " DATA "/token.txt yet.");
                  } } };
    }
};
void show_token(bool change) {
    auto s = std::make_shared<TokenScreen>();
    s->title = "Your token";
    s->changing = change;
    if (change) push(s);
    else set_tabs({ s }, { "Welcome" }, 0);
}

int main() {
    core_start();
    std::string theme_name;
    if (read_file(DATA "/theme.txt", theme_name, 16) && theme_name == "light") set_dark(false);
    bool network = net_start();
    corner_secret = []() { if (current() && current()->title == "Me") show_recap(); };
    every_frame = []() {
        static u64 last;
        u64 now = osGetTime();
        if (!last || now < last) last = now;
        if (now - last >= 30 * 1000) { if (now - last < 45 * 1000) count_time(30); last = now; }
    };
    std::string token = network ? stored_token() : "";
    if (!token.empty()) {
        net_set_token(token);
        read_file(DATA "/account.txt", account, 40);
        account = trim(account);
    }
    if (!token.empty() && !account.empty()) show_main(0);
    else {
        show_token(false);
        if (!network) notice("The network could not start.");
        else if (!token.empty()) sign_in(token, false);
    }
    core_loop();
    return 0;
}
