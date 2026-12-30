/* OldChat for the PS Vita: an unofficial Character.AI client. */
#include <cctype>
#include <cstring>
#include <psp2/io/fcntl.h>
#include <psp2/kernel/openpsid.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/rng.h>
#include <openssl/evp.h>
#include <openssl/sha.h>
#include "app.h"
#include "net.h"

int _newlib_heap_size_user = 128 * 1024 * 1024;

// ---------------------------------------------------------------- the token
// Kept encrypted with a key made from this console's ID, so a copied memory card does not give it away.
// Software running on this Vita could still work the key out.
static void key_of_console(unsigned char key[32]) {
    SceKernelOpenPsId id;
    std::memset(&id, 0, sizeof id);
    sceKernelGetOpenPsId(&id);
    std::string seed = "OldChatVita token 1";
    seed.append((const char *)&id, sizeof id);
    SHA256((const unsigned char *)seed.data(), seed.size(), key);
}
// file = 12 bytes of IV, 16 of tag, then the encrypted token
static std::string unlock(const std::string &file) {
    if (file.size() <= 28 || file.size() > 400) return "";
    unsigned char key[32], out[400];
    key_of_console(key);
    const unsigned char *d = (const unsigned char *)file.data();
    EVP_CIPHER_CTX *c = EVP_CIPHER_CTX_new();
    int n = 0, last = 0;
    bool ok = c && EVP_DecryptInit_ex(c, EVP_aes_256_gcm(), nullptr, key, d) &&
              EVP_DecryptUpdate(c, out, &n, d + 28, (int)file.size() - 28) &&
              EVP_CIPHER_CTX_ctrl(c, EVP_CTRL_GCM_SET_TAG, 16, (void *)(d + 12)) && EVP_DecryptFinal_ex(c, out + n, &last);
    EVP_CIPHER_CTX_free(c);
    return ok ? std::string((const char *)out, n + last) : "";
}
static bool keep_token(const std::string &token) {
    unsigned char key[32], iv[12], tag[16], out[400];
    if (token.size() > 300) return false;
    key_of_console(key);
    sceKernelGetRandomNumber(iv, sizeof iv);
    EVP_CIPHER_CTX *c = EVP_CIPHER_CTX_new();
    int n = 0, last = 0;
    bool ok = c && EVP_EncryptInit_ex(c, EVP_aes_256_gcm(), nullptr, key, iv) &&
              EVP_EncryptUpdate(c, out, &n, (const unsigned char *)token.data(), (int)token.size()) &&
              EVP_EncryptFinal_ex(c, out + n, &last) && EVP_CIPHER_CTX_ctrl(c, EVP_CTRL_GCM_GET_TAG, 16, tag);
    EVP_CIPHER_CTX_free(c);
    if (!ok) return false;
    std::string file((const char *)iv, 12);
    file.append((const char *)tag, 16);
    file.append((const char *)out, n + last);
    std::string back;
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
            if (keep_token(token)) sceIoRemove(DATA "/token.txt");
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
        text("OldChat needs your token. The easiest way: put it in " DATA "/token.txt with VitaShell, then press Square. "
             "Or press Triangle and type it.");
        text("The token gives access to your account. Never share it. It is only sent to Character.AI and is kept "
             "encrypted on this Vita.");
    }
    std::vector<Action> actions() override {
        bool change = changing;
        return { { 0x1000, "Type the token", [change]() {
                      ask("Character.AI token", "", 190, false, [change](const std::string &t) { sign_in(t, change); });
                  } },
                 { 0x8000, "Read token.txt", [change]() {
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
        static uint64_t last;
        uint64_t now = sceKernelGetProcessTimeWide();
        if (!last) last = now;
        if (now - last >= 30 * 1000000ULL) { count_time(30); last = now; }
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
    sceKernelExitProcess(0);
    return 0;
}
