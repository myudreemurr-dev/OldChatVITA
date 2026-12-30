// The Me tab: profile, personas, lorebooks, cache, theme, updates, and the hidden recap.
#include <algorithm>
#include <cstdio>
#include <psp2/io/fcntl.h>
#include <openssl/sha.h>
#include "app.h"
#include "net.h"

#define API "https://neo.character.ai/"
#define PLUS "https://plus.character.ai/"

// ---------------------------------------------------------------- personas
// The account settings hold the default persona and the per-character ones. Blocking; "" = saved.
static std::string change_settings(const std::function<void(Json &)> &change) {
    std::string error;
    Json settings = api("GET", PLUS "chat/user/settings/", nullptr, error);
    if (!settings.is_object()) return error.empty() ? "Could not read your settings." : error;
    change(settings);
    Json j = api("POST", PLUS "chat/user/update_settings/", &settings, error);
    return j["success"].truth() ? "" : error.empty() ? "The setting was not saved." : error;
}
static void settings_job(std::function<void(Json &)> change, std::function<void()> saved) {
    auto error = std::make_shared<std::string>();
    run_job([=]() { *error = change_settings(change); }, [=]() {
        if (!error->empty()) notice(*error);
        else if (saved) saved();
    });
}

struct PersonaScreen : Screen {
    std::string id, name, definition;                        // id "" = new
    Json persona;
    bool is_default = false;
    std::shared_ptr<PersonaScreen> self() { return std::static_pointer_cast<PersonaScreen>(shared_from_this()); }
    void start() override {
        if (id.empty()) return;
        loading = true;
        auto s = self();
        fetch(API "character/v1/get_persona/" + id, [s](const Json &j, const std::string &error) {
            s->loading = false;
            s->persona = j["persona"];
            if (!s->persona.is_object()) { toast(error.empty() ? "Persona not found." : error); return; }
            s->name = person_name(s->persona);
            s->definition = s->persona["definition"].str();
            s->rebuild();
        });
    }
    void build() override {
        if (!id.empty() && !persona.is_object()) return;
        auto s = self();
        Item &a = row("Name", "");
        a.value = name.empty() ? "3 to 20 characters" : name;
        a.ok = [s]() { ask("Persona name", s->name, 20, false, [s](const std::string &t) { s->name = trim(t); s->rebuild(); }); };
        header("Who you are in chats");
        if (!definition.empty()) text(definition);
        button(definition.empty() ? "Write the description" : "Change the description", [s]() {
            ask("Who you are (750 characters)", s->definition, 750, true,
                [s](const std::string &t) { s->definition = t; s->rebuild(); });
        });
        header("");
        button("Save", [s]() {
            if (letters(s->name) < 3) { notice("The name needs 3 to 20 characters."); return; }
            s->write(obj({ { "name", s->name }, { "title", s->name }, { "participant__name", s->name },
                           { "definition", s->definition } }));
        });
        if (id.empty()) return;
        button(is_default ? "Stop using as default" : "Use as default", [s]() {
            std::string value = s->is_default ? "" : s->id;
            settings_job([value](Json &j) { j.set("default_persona_id", value); },
                         [s]() { s->is_default = !s->is_default; s->rebuild(); toast("Saved."); });
        });
        button("Delete persona", [s]() {
            confirm("Delete this persona?", "Delete", [s]() { s->write(obj({ { "archived", true } })); });
        });
    }
    void write(const Json &changes) {                        // create or update
        std::string url = API "character/v1/create_persona";
        Json body;
        if (!id.empty()) {
            url = API "character/v1/update_persona";
            body = persona;
            body.set("external_id", id);
        } else {
            body = obj({ { "identifier", "id:" + net_uuid() }, { "categories", Json::array() }, { "visibility", "PRIVATE" },
                { "copyable", false }, { "description", "This is my persona." }, { "greeting", "Hello! This is my persona" },
                { "avatar_rel_path", "" }, { "avatar_file_name", "" }, { "img_gen_enabled", false },
                { "base_img_prompt", "" }, { "voice_id", "" }, { "strip_img_prompt_from_msg", false } });
        }
        for (auto &c : changes.o) body.set(c.first, c.second);
        auto s = self();
        send("POST", url, body, [s](const Json &j, const std::string &error) {
            std::string status = j["status"].str();
            if (j.is_null() || (!status.empty() && status != "OK")) {
                notice(!error.empty() ? error : j["error"].str().empty() ? "Not saved." : j["error"].str());
                return;
            }
            toast("Saved.");
            pop_if(s.get());
        });
    }
};
static void show_persona(const std::string &id, bool is_default) {
    auto s = std::make_shared<PersonaScreen>();
    s->title = id.empty() ? "New persona" : "Persona";
    s->id = id;
    s->is_default = is_default;
    push(s);
}

// All your personas. With a character: pick the one used with it.
struct PersonasScreen : Screen {
    std::string character, now;
    Json list;
    std::shared_ptr<PersonasScreen> self() { return std::static_pointer_cast<PersonasScreen>(shared_from_this()); }
    void shown() override {
        empty = "No persona yet.";
        loading = true;
        auto s = self();
        std::string cid = character;
        auto personas = std::make_shared<Json>(), settings = std::make_shared<Json>();
        auto error = std::make_shared<std::string>();
        run_job([=]() {
            *personas = api("GET", API "character/v1/get_user_personas?force_refresh=1", nullptr, *error);
            *settings = api("GET", PLUS "chat/user/settings/", nullptr, *error);
        }, [=]() {
            s->loading = false;
            if (!(*personas)["personas"].is_array()) { toast(*error); return; }
            s->list = (*personas)["personas"];
            s->now = cid.empty() ? (*settings)["default_persona_id"].str() : (*settings)["personaOverrides"][cid].str();
            s->rebuild();
        });
    }
    void build() override {
        if (!list.is_array()) return;
        auto s = self();
        if (!character.empty()) {
            text("Used in your chats with this character. Create personas in the Me tab.");
            Item &d = row("Use my default persona");
            d.checked = now.empty();
            d.ok = [s]() { s->pick(""); };
        }
        for (const Json &p : list.a) {
            std::string pid = p["external_id"].str();
            Item &i = row(person_name(p));
            i.checked = pid == now;
            bool is = pid == now;
            if (character.empty()) i.ok = [pid, is]() { show_persona(pid, is); };
            else i.ok = [s, pid]() { s->pick(pid); };
        }
    }
    void pick(const std::string &pid) {
        auto s = self();
        std::string cid = character;
        settings_job([cid, pid](Json &j) {
            Json o = j["personaOverrides"].is_object() ? j["personaOverrides"] : Json::object();
            if (pid.empty()) o.erase(cid); else o.set(cid, pid);
            j.set("personaOverrides", o);
        }, [s, pid]() { s->now = pid; s->rebuild(); });
    }
    std::vector<Action> actions() override {
        if (!character.empty()) return {};
        return { { 0x1000, "New persona", []() { show_persona("", false); } } };
    }
};
void show_personas(const std::string &character) {
    auto s = std::make_shared<PersonasScreen>();
    s->title = "Personas";
    s->character = character;
    push(s);
}

// ---------------------------------------------------------------- lorebooks
// Sets (or with "" removes) the lorebook of one chat
static void set_chat_lorebook(const std::string &chat, const std::string &lorebook) {
    bool has = !lorebook.empty();
    send("PATCH", API "chat/" + chat + "/lorebook", obj({ { "lorebook_id", lorebook } }),
         [has](const Json &j, const std::string &error) {
             notice(j.is_null() ? error : has ? "Lorebook set for this chat." : "Lorebook removed from this chat.");
         });
}
struct LorebookScreen : Screen {
    std::string id, chat;
    Json book;
    void start() override {
        empty = "This lorebook cannot be read.";
        loading = true;
        auto s = std::static_pointer_cast<LorebookScreen>(shared_from_this());
        fetch(API "lorebooks/" + id + "/", [s](const Json &j, const std::string &error) {
            s->loading = false;
            const Json &b = j["lorebook"].is_object() ? j["lorebook"] : j;
            if (!b.is_object()) { if (!s->book.is_object()) toast(error); return; }
            s->book = b;
            s->rebuild();
        });
    }
    void build() override {
        if (!book.is_object()) return;
        header(book["name"].str());
        if (!book["description"].str().empty()) text(book["description"].str());
        if (!chat.empty()) {
            std::string c = chat, l = id;
            button("Use in this chat", [c, l]() { set_chat_lorebook(c, l); });
            button("Other lorebooks", [c]() { show_lorebooks(c); });
        }
        for (const Json &lore : book["lores"].a) {
            header(lore["name"].str());
            std::string body = lore["description"].str(), words;
            for (const Json &w : lore["keywords"].a)
                if (w.type == Json::STRING) words += (words.empty() ? "" : ", ") + w.s;
            if (!words.empty()) body += "\n\nKeywords: " + words;
            text(body);
        }
    }
};
void show_lorebook(const std::string &id, const std::string &chat, const Json &info) {
    if (id.empty()) return;
    auto s = std::make_shared<LorebookScreen>();
    s->title = "Lorebook";
    s->id = id;
    s->chat = chat;
    s->book = info;
    push(s);
}
struct LorebooksScreen : Screen {
    std::string chat;
    Json mine, found;
    int search = 0;
    std::shared_ptr<LorebooksScreen> self() { return std::static_pointer_cast<LorebooksScreen>(shared_from_this()); }
    void start() override {
        empty = "No lorebook yet. Search the public ones with Triangle.";
        loading = true;
        auto s = self();
        fetch(API "lorebooks/", [s](const Json &j, const std::string &error) {
            s->loading = false;
            if (j.is_null()) toast(error);
            s->mine = j["lorebooks"];
            s->rebuild();
        });
    }
    void books(const Json &list) {
        for (const Json &b : list.a) {
            Item &i = row(b["name"].str(), plain(b["description"].str()));
            std::string id = b["lorebook_id"].str(), c = chat;
            Json info = b;
            i.ok = [=]() { show_lorebook(id, c, info); };
        }
    }
    void build() override {
        if (!found.is_null()) { header(found.a.empty() ? "No results" : "Results"); books(found); }
        if (!mine.a.empty()) { header("My lorebooks"); books(mine); }
    }
    std::vector<Action> actions() override {
        auto s = self();
        std::vector<Action> a = { { 0x1000, "Search public lorebooks", [s]() {
            ask("Search lorebooks", "", 100, false, [s](const std::string &t) {
                if (trim(t).empty()) return;
                int number = ++s->search;
                fetch(API "search/v1/lorebook?limit=20&attachable_only=true&query=" + net_escape(trim(t)),
                      [s, number](const Json &j, const std::string &error) {
                          if (number != s->search) return;
                          if (j.is_null()) { toast(error); return; }
                          s->found = j["lorebooks"].is_array() ? j["lorebooks"] : Json::array();
                          s->scroll = 0;
                          s->selected = -1;
                          s->rebuild();
                      });
            });
        } } };
        if (!chat.empty()) {
            std::string c = chat;
            a.push_back({ 0x8000, "Use none", [c]() { set_chat_lorebook(c, ""); } });
        }
        return a;
    }
};
void show_lorebooks(const std::string &chat) {
    auto s = std::make_shared<LorebooksScreen>();
    s->title = "Lorebooks";
    s->chat = chat;
    push(s);
}

// ---------------------------------------------------------------- updates from the GitHub releases
static bool newer(const std::string &a, const std::string &b) {        // a > b, "1.10" after "1.9"
    size_t i = 0, j = 0;
    while (i < a.size() || j < b.size()) {
        long x = 0, y = 0;
        while (i < a.size() && a[i] != '.') x = x * 10 + (a[i++] >= '0' && a[i - 1] <= '9' ? a[i - 1] - '0' : 0);
        while (j < b.size() && b[j] != '.') y = y * 10 + (b[j++] >= '0' && b[j - 1] <= '9' ? b[j - 1] - '0' : 0);
        if (x != y) return x > y;
        i++;
        j++;
    }
    return false;
}
static void download(const Json &asset, const std::string &version) {
    std::string url = asset["browser_download_url"].str(), digest = asset["digest"].str();
    if (url.compare(0, 36, "https://github.com/myudreemurr-dev/O")) { notice("Unexpected download address."); return; }
    std::string safe;
    for (char c : version) if ((c >= '0' && c <= '9') || c == '.') safe += c;
    std::string path = DATA "/OldChatVita-" + safe + ".vpk";
    auto result = std::make_shared<std::string>();
    auto percent = std::make_shared<int>(-1);
    net_cancel = 0;
    menu("Downloading the update...", { { "Cancel download", []() { net_cancel = 1; } } });
    run_job([=]() {
        std::string data, error;
        if (!net_public(url, data, error, [percent](long long done, long long total) {
                int p = total > 0 ? (int)(done * 100 / total) : -1;
                if (p != *percent) {
                    *percent = p;
                    post([p]() { if (p >= 0) toast("Downloading: " + std::to_string(p) + " %"); });
                }
            })) { *result = "Download failed. " + error; return; }
        unsigned char sum[SHA256_DIGEST_LENGTH];
        SHA256((const unsigned char *)data.data(), data.size(), sum);
        char hex[2 * SHA256_DIGEST_LENGTH + 1];
        for (int i = 0; i < SHA256_DIGEST_LENGTH; i++) std::snprintf(hex + i * 2, 3, "%02x", sum[i]);
        if (digest != std::string("sha256:") + hex) { *result = "The download does not match its SHA-256. Nothing was saved."; return; }
        *result = write_file(path, data) ? "Downloaded and verified. Install it with VitaShell:\n" + path
                                         : "Could not save the file.";
    }, [=]() { notice(*result); });
}
static void check_update() {
    toast("Checking for updates...");
    auto release = std::make_shared<Json>();
    auto error = std::make_shared<std::string>();
    run_job([=]() {
        std::string data;
        if (net_public("https://api.github.com/repos/myudreemurr-dev/OldChatVITA/releases/latest", data, *error))
            *release = Json::parse(data);
    }, [=]() {
        std::string latest = (*release)["tag_name"].str();
        if (!latest.empty() && latest[0] == 'v') latest = latest.substr(1);
        if (latest.empty()) { notice("No release found. " + *error); return; }
        Json asset;
        for (const Json &a : (*release)["assets"].a) {
            std::string n = a["name"].str();
            if (n.size() > 4 && n.substr(n.size() - 4) == ".vpk") asset = a;
        }
        if (!newer(latest, VERSION)) { notice("You have " VERSION ". Latest release: " + latest + ". Nothing to update."); return; }
        if (!asset.is_object()) { notice("The new release has no .vpk file."); return; }
        confirm("OldChat " + latest + " is available.", "Download", [asset, latest]() { download(asset, latest); });
    });
}

// ---------------------------------------------------------------- Me
struct MeScreen : Screen {
    std::string name, username, saved_username, bio, avatar, avatar_type, size = "...";
    bool complete = false;
    std::shared_ptr<MeScreen> self() { return std::static_pointer_cast<MeScreen>(shared_from_this()); }
    void start() override { load(); }
    void shown() override {
        auto s = self();
        auto bytes = std::make_shared<long long>(0);
        run_job([=]() { *bytes = folder_size(DATA "/cache"); }, [=]() {
            char t[32];
            std::snprintf(t, sizeof t, "%.1f MB", *bytes / 1048576.0);
            s->size = t;
            s->rebuild();
        });
    }
    void load() {
        loading = true;
        auto s = self();
        auto me = std::make_shared<Json>(), pub = std::make_shared<Json>();
        auto error = std::make_shared<std::string>();
        run_job([=]() {
            *me = api("GET", PLUS "chat/user/", nullptr, *error);
            std::string u = (*me)["user"]["user"]["username"].str();
            if (u.empty()) return;
            Json body = obj({ { "username", u } });
            *pub = api("POST", PLUS "chat/user/public/", &body, *error)["public_user"];
        }, [=]() {
            s->loading = false;
            const Json &outer = (*me)["user"], &user = outer["user"], &acct = user["account"];
            auto first = [](std::initializer_list<std::string> v) { for (auto &x : v) if (!x.empty()) return x; return std::string(); };
            s->username = s->saved_username = user["username"].str();
            s->name = first({ acct["name"].str(), outer["name"].str(), (*pub)["name"].str() });
            s->bio = first({ user["bio"].str(), outer["bio"].str(), (*pub)["bio"].str() });
            s->avatar = first({ acct["avatar_file_name"].str(), (*pub)["avatar_file_name"].str() });
            s->avatar_type = acct["avatar_type"].str();
            // without the current bio, saving could erase it
            s->complete = !s->username.empty() && (pub->is_object() || !user["bio"].is_null() || !outer["bio"].is_null());
            if (!s->complete) toast(error->empty() ? "Could not load your profile." : *error);
            s->rebuild();
        });
    }
    void save() {
        if (letters(name) < 2) { notice("The name needs 2 to 50 characters."); return; }
        if (letters(username) < 2) { notice("The username needs 2 to 20 characters."); return; }
        Json body = obj({ { "name", name }, { "username", username }, { "bio", bio } });
        if (!avatar.empty()) {                               // send the current picture back so it is kept
            body.set("avatar_type", avatar_type.empty() ? "UPLOADED" : avatar_type);
            body.set("avatar_rel_path", avatar);
        } else body.set("avatar_type", "DEFAULT");
        auto s = self();
        std::string u = username;
        send("POST", PLUS "chat/user/update/", body, [s, u](const Json &j, const std::string &error) {
            std::string status = j["status"].str();
            if (status != "OK") { notice(!error.empty() ? error : status.empty() ? "Not saved." : status); return; }
            s->saved_username = u;
            toast("Profile saved.");
        });
    }
    void field(const char *label, std::string MeScreen::*value, int max, bool multiline) {
        auto s = self();
        Item &i = row(label);
        i.value = plain(this->*value);
        i.ok = [s, label, value, max, multiline]() {
            ask(label, (*s).*value, max, multiline, [s, value](const std::string &t) {
                (*s).*value = trim(t);
                s->rebuild();
            });
        };
    }
    void build() override {
        auto s = self();
        if (complete) {
            items.push_back(Item());
            items.back().kind = Item::PROFILE;
            items.back().title = name.empty() ? username : name;
            items.back().sub = "@" + saved_username;
            items.back().picture = avatar;
            header("Profile");
            field("Name", &MeScreen::name, 50, false);
            field("Username", &MeScreen::username, 20, false);
            field("Bio", &MeScreen::bio, 500, true);
            button("Save profile", [s]() { s->save(); });
            button("View public profile", [s]() { show_user(s->saved_username); });
        }
        header("Creations");
        row("Create a character").ok = []() { show_editor(Json()); };
        row("My characters").ok = []() { show_my_characters(); };
        row("Personas").ok = []() { show_personas(""); };
        row("Lorebooks").ok = []() { show_lorebooks(""); };
        header("App");
        row("Check for updates").ok = []() { check_update(); };
        Item &t = row("Dark theme");
        t.value = is_dark() ? "On" : "Off";
        t.ok = [s]() {
            set_dark(!is_dark());
            write_file(DATA "/theme.txt", is_dark() ? "dark" : "light");
            s->rebuild();
        };
        Item &c = row("Clear cache");
        c.value = size;
        c.ok = [s]() {
            forget_pictures();
            run_job([]() { remove_tree(DATA "/cache"); make_dir(DATA "/cache"); make_dir(DATA "/cache/pictures"); },
                    [s]() { s->size = "0.0 MB"; s->rebuild(); toast("Cache cleared."); });
        };
        row("Change token").ok = []() { show_token(true); };
        if (!complete && !loading) button("Reload my profile", [s]() { s->load(); });
        text("OldChat " VERSION);
    }
};
ScreenPtr me_screen() { auto s = std::make_shared<MeScreen>(); s->title = "Me"; return s; }

// ---------------------------------------------------------------- ???
static std::string duration(long long seconds) {
    long long m = seconds / 60;
    if (m < 1) return "less than a minute";
    return m < 60 ? std::to_string(m) + " min" : std::to_string(m / 60) + " h " + std::to_string(m % 60) + " min";
}
struct RecapScreen : Screen {
    void value(const std::string &label, const std::string &v) { row(label).value = v; }
    void build() override {
        Json d = load_saved("stats");
        std::vector<Json> top;
        for (auto &c : d["characters"].o) top.push_back(c.second);
        std::sort(top.begin(), top.end(), [](const Json &a, const Json &b) { return a["n"].num() > b["n"].num(); });
        if (!top.empty()) header("You talked most with");
        for (size_t i = 0; i < top.size() && i < 5; i++) {
            long long n = top[i]["n"].num();
            Item &r = row(top[i]["name"].str(), std::to_string(n) + (n > 1 ? " times" : " time"));
            r.has_picture = true;
            r.picture = top[i]["avatar"].str();
        }
        header("Your messages");
        value("Messages sent", std::to_string(d["sent"].num()));
        value("Letters typed", std::to_string(d["letters"].num()));
        value("Longest message", std::to_string(d["longest"].num()) + " letters");
        value("Continue pressed", std::to_string(d["continued"].num()));
        value("Regenerated", std::to_string(d["regenerated"].num()));
        size_t best = 0;
        const Json &hours = d["hours"];
        for (size_t i = 1; i < hours.a.size(); i++) if (hours.at(i).num() > hours.at(best).num()) best = i;
        value("Favourite hour", hours.at(best).num() ? std::to_string(best) + ":00" : "-");
        header("The app");
        value("Time in OldChat", duration(d["seconds"].num()));
        value("Characters met", std::to_string(top.size()));
        value("Counting since", d["since"].str().empty() ? "today" : d["since"].str());
        value("OldChat", VERSION);
        value("Console", "PS Vita");
        text("Counted on this Vita only. Nothing is sent anywhere.");
    }
    std::vector<Action> actions() override {
        auto s = std::static_pointer_cast<RecapScreen>(shared_from_this());
        return { { 0x8000, "Reset", [s]() {
            confirm("Start counting again from zero?", "Reset", [s]() {
                save_json("stats", Json::object());
                s->rebuild();
            });
        } } };
    }
};
void show_recap() {
    auto s = std::make_shared<RecapScreen>();
    s->title = "Your recap";
    push(s);
}
