// Recent chats, For You, Discover, character and creator profiles, chat history and model.
#include <algorithm>
#include <cctype>
#include <set>
#include "app.h"
#include "img.h"
#include "net.h"

#define API "https://neo.character.ai/"
#define PLUS "https://plus.character.ai/"

static std::string lower(std::string s) {
    for (char &c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

// ---------------------------------------------------------------- recent chats
struct ChatsScreen : Screen {
    Json chats = Json::array();
    std::string next, query;
    bool more = false, paged = false;

    std::shared_ptr<ChatsScreen> self() { return std::static_pointer_cast<ChatsScreen>(shared_from_this()); }
    static Json join(const Json &a, const Json &b) {          // a, then what b has that a has not
        Json all = a.is_array() ? a : Json::array();
        std::set<std::string> ids;
        for (const Json &c : all.a) ids.insert(c["chat_id"].str());
        for (const Json &c : b.a)
            if (ids.insert(c["chat_id"].str()).second) all.add(c);
        return all;
    }
    void keep() { save_json("chats", chats); }
    void start() override {
        empty = "No recent chats. Start one from For You or Discover.";
        Json saved = load_saved("chats");
        if (saved.is_array()) chats = saved;
    }
    void shown() override { load(); }
    void load() {
        if (loading) return;
        loading = true;
        auto s = self();
        fetch(API "chats/recent/?include_restricted=true", [s](const Json &j, const std::string &error) {
            s->loading = false;
            if (j.is_null()) { toast(error); return; }
            if (s->paged) s->chats = join(j["chats"], s->chats);   // keep the older pages and their cursor
            else { s->chats = j["chats"]; s->next = j["meta"]["next_token"].str(); }
            s->keep();
            s->rebuild();
            if (!s->query.empty() || s->max_scroll() == 0) s->load_more();
        });
    }
    void load_more() {
        if (more || next.empty()) return;
        more = true;
        rebuild();
        auto s = self();
        std::string cursor = next;
        fetch(API "chats/recent/?include_restricted=true&next_token=" + net_escape(cursor),
              [s, cursor](const Json &j, const std::string &error) {
                  s->more = false;
                  if (cursor != s->next) { s->rebuild(); return; }      // reloaded meanwhile
                  if (j.is_null()) { toast(error); s->rebuild(); return; }
                  const Json &older = j["chats"];
                  std::string after = j["meta"]["next_token"].str();
                  // the first page again would mean the cursor was ignored: stop there
                  bool again = !older.a.empty() && !s->chats.a.empty() &&
                               older.at(0)["chat_id"].str() == s->chats.at(0)["chat_id"].str();
                  s->next = again || older.a.empty() || after == cursor ? "" : after;
                  size_t before = s->chats.a.size();
                  s->chats = join(s->chats, older);
                  s->paged = true;
                  s->keep();
                  s->rebuild();
                  if (!s->query.empty() || s->chats.a.size() == before) s->load_more();
              });
    }
    void at_bottom() override { if (query.empty() && !loading) load_more(); }
    void build() override {
        std::string q = lower(query);
        if (!query.empty()) header("Search: " + query);
        for (const Json &c : chats.a) {
            std::string name = c["character_name"].str();
            std::string last = plain(c["preview_turns"].at(0)["candidates"].at(0)["raw_content"].str());
            if (!q.empty() && lower(name + "\n" + last).find(q) == std::string::npos) continue;
            Item &i = row(name, last);
            i.has_picture = true;
            i.picture = c["character_avatar_uri"].str();
            std::string chat = c["chat_id"].str(), cid = c["character_id"].str(), face = i.picture;
            i.ok = [=]() { open_chat(chat, cid, name, face); };
            auto s = self();
            i.hold = [=]() {
                menu(name, { { "Open chat", [=]() { open_chat(chat, cid, name, face); } },
                             { "Character profile", [=]() { show_character(cid, name, face, Json()); } },
                             { "Remove from recent chats", [=]() {
                                  confirm("Remove " + name + " from your recent chats?", "Remove", [=]() { s->hide(cid); });
                              }, true },
                             { "Cancel", nullptr } });
            };
        }
        if (more) text("Loading more chats...");
    }
    void hide(const std::string &cid) {
        auto s = self();
        auto ok = std::make_shared<bool>(false);
        auto error = std::make_shared<std::string>();
        run_job([=]() {                                       // the website makes both calls; one is enough
            Json recent = api("PUT", API "chats/recent/" + cid + "/hide", nullptr, *error);
            Json body = obj({ { "character_external_id", cid } });
            Json history = api("POST", PLUS "chat/history/hide/", &body, *error);
            *ok = !recent.is_null() || history["status"].str() == "OK";
        }, [=]() {
            if (!*ok) { notice(error->empty() ? "Could not remove the chat." : *error); return; }
            Json left = Json::array();
            for (const Json &c : s->chats.a) if (c["character_id"].str() != cid) left.add(c);
            s->chats = left;
            s->keep();
            s->selected = -1;
            s->rebuild();
        });
    }
    std::vector<Action> actions() override {
        auto s = self();
        std::vector<Action> a = { { 0x1000, "Search", [s]() {
            ask("Search your chats", s->query, 100, false, [s](const std::string &t) {
                s->query = trim(t);
                s->selected = -1;
                s->scroll = 0;
                s->rebuild();
                if (!s->query.empty()) s->load_more();        // search every chat, not only the loaded ones
            });
        } }, { 0x8000, "Refresh", [s]() { s->paged = false; s->load(); } } };
        if (selected >= 0 && selected < (int)items.size() && items[selected].hold) {
            auto hold = items[selected].hold;
            a.push_back({ 0x0008, "Menu", hold });
        }
        return a;
    }
    bool back() override {
        if (query.empty()) return false;
        query.clear();
        rebuild();
        return true;
    }
};
ScreenPtr chats_screen() { return std::make_shared<ChatsScreen>(); }

// ---------------------------------------------------------------- For You and Discover
struct FeedScreen : Screen {
    Json sections = Json::array();                           // {title, list}
    std::string cursor;
    bool fetched = false;
    std::shared_ptr<FeedScreen> self() { return std::static_pointer_cast<FeedScreen>(shared_from_this()); }
    void start() override {
        empty = "Nothing to show. Press Square to try again.";
        Json saved = load_saved("foryou");
        if (saved.is_array()) sections = saved;
        feed(false);
    }
    void feed(bool more_of_it) {
        if (loading || (more_of_it && cursor.empty())) return;
        loading = true;
        Json types = Json::array();
        for (int t : { 3, 7, 8, 9, 10, 11 }) types.add(t);
        Json body = obj({ { "page_size", 10 }, { "options", obj({ { "component_types", types } }) } });
        if (more_of_it) body.set("cursor", cursor);
        Json old = more_of_it && !sections.a.empty() ? sections.at(0)["list"] : Json::array();
        auto s = self();
        send("POST", "https://feed.api.character.ai/api/feed/recommended", body,
             [s, old, more_of_it](const Json &j, const std::string &error) {
                 s->loading = false;
                 if (j.is_null()) { toast(error); return; }
                 Json list = old;
                 std::set<std::string> seen;
                 for (const Json &c : list.a) seen.insert(c["external_id"].str());
                 for (const Json &item : j["contents"].a) {
                     const Json &c = item["character_item"];
                     if (c.is_object() && seen.insert(c["external_id"].str()).second) list.add(c);
                 }
                 s->cursor = list.a.size() > old.a.size() ? j["next_cursor"].str() : "";
                 s->sections = Json::array();
                 s->sections.add(obj({ { "title", "For you" }, { "list", list } }));
                 if (!more_of_it) save_json("foryou", s->sections);
                 s->rebuild();
             });
    }
    void at_bottom() override { feed(true); }
    void build() override {
        for (const Json &section : sections.a) {
            header(section["title"].str());
            for (const Json &c : section["list"].a)
                person_row(*this, c, plain(c["title"].str().empty() ? c["greeting"].str() : c["title"].str()));
        }
    }
    std::vector<Action> actions() override {
        auto s = self();
        return { { 0x8000, "Refresh", [s]() { s->scroll = 0; s->feed(false); } } };
    }
};
ScreenPtr for_you_screen() { return std::make_shared<FeedScreen>(); }

struct DiscoverScreen : Screen {
    Json home = Json::array(), results;
    std::string query;
    int search = 0;
    std::shared_ptr<DiscoverScreen> self() { return std::static_pointer_cast<DiscoverScreen>(shared_from_this()); }
    void start() override {
        empty = "No characters to show. Try the search.";
        Json saved = load_saved("discover");
        if (saved.is_array()) home = saved;
        load();
    }
    void load() {
        if (loading) return;
        loading = true;
        auto s = self();
        auto found = std::make_shared<Json>(Json::array());
        auto error = std::make_shared<std::string>();
        run_job([=]() {
            std::string ignored;
            Json featured = api("GET", PLUS "chat/characters/featured_v2/", nullptr, ignored);
            if (!featured["characters"].a.empty())
                found->add(obj({ { "title", "Featured" }, { "list", featured["characters"] } }));
            Json j = api("GET", PLUS "chat/curated_categories/characters/", nullptr, *error);
            auto categories = j["characters_by_curated_category"].o;
            std::sort(categories.begin(), categories.end(),
                      [](const std::pair<std::string, Json> &a, const std::pair<std::string, Json> &b) { return a.first < b.first; });
            for (auto &c : categories)
                if (!c.second.a.empty()) found->add(obj({ { "title", c.first }, { "list", c.second } }));
        }, [=]() {
            s->loading = false;
            if (found->a.empty()) { if (!error->empty()) toast(*error); return; }
            s->home = *found;
            save_json("discover", s->home);
            s->rebuild();
        });
    }
    void find(const std::string &what) {
        query = what;
        int number = ++search;
        selected = -1;
        scroll = 0;
        results = Json();
        rebuild();
        auto s = self();
        fetch(API "search/v1/character?query=" + net_escape(what), [s, number](const Json &j, const std::string &error) {
            if (number != s->search) return;
            if (j.is_null()) toast(error);
            s->results = j["characters"].is_array() ? j["characters"] : Json::array();
            s->rebuild();
        });
    }
    void build() override {
        if (!query.empty()) {
            header(results.is_null() ? "Searching..." : results.a.empty() ? "No results for " + query : "Results for " + query);
            for (const Json &c : results.a)
                person_row(*this, c, plain(c["title"].str().empty() ? c["greeting"].str() : c["title"].str()));
            return;
        }
        for (const Json &section : home.a) {
            header(section["title"].str());
            for (const Json &c : section["list"].a)
                person_row(*this, c, plain(c["title"].str().empty() ? c["greeting"].str() : c["title"].str()));
        }
    }
    std::vector<Action> actions() override {
        auto s = self();
        return { { 0x1000, "Search", [s]() {
                      ask("Search characters", s->query, 100, false, [s](const std::string &t) {
                          if (!trim(t).empty()) s->find(trim(t));
                      });
                  } },
                 { 0x8000, "Refresh", [s]() { s->load(); } },
                 { 0x0008, "Open a link", []() {
                      ask("Character link or ID", "", 300, false, [](const std::string &t) {
                          std::string id = trim(t);
                          id = id.substr(0, id.find('?'));
                          while (!id.empty() && id.back() == '/') id.pop_back();
                          id = id.substr(id.find_last_of('/') + 1);
                          if (!id.empty()) start_chat(id, "", "");
                      });
                  } } };
    }
    bool back() override {
        if (query.empty()) return false;
        query.clear();
        search++;
        selected = -1;
        scroll = 0;
        rebuild();
        return true;
    }
};
ScreenPtr discover_screen() { return std::make_shared<DiscoverScreen>(); }

// ---------------------------------------------------------------- a creator
struct UserScreen : Screen {
    std::string username;
    Json info;
    void start() override {
        empty = "Profile not found.";
        loading = true;
        auto s = std::static_pointer_cast<UserScreen>(shared_from_this());
        send("POST", PLUS "chat/user/public/", obj({ { "username", username } }), [s](const Json &j, const std::string &error) {
            s->loading = false;
            if (j.is_null()) toast(error);
            s->info = j["public_user"];
            s->rebuild();
        });
    }
    void build() override {
        if (!info.is_object()) return;
        std::string detail = "@" + username;
        if (!info["num_followers"].is_null())
            detail += "  -  " + info["num_followers"].str() + " followers  -  " + info["num_following"].str() + " following";
        items.push_back(Item());
        items.back().kind = Item::PROFILE;
        items.back().title = info["name"].str().empty() ? username : info["name"].str();
        items.back().sub = detail;
        items.back().picture = info["avatar_file_name"].str();
        if (!info["bio"].str().empty()) { header("Bio"); text(info["bio"].str()); }
        header(info["characters"].a.empty() ? "No public characters" : "Characters");
        for (const Json &c : info["characters"].a) person_row(*this, c, plain(c["title"].str()));
    }
};
void show_user(const std::string &username) {
    if (username.empty()) return;
    auto s = std::make_shared<UserScreen>();
    s->title = "Profile";
    s->username = username;
    push(s);
}

// ---------------------------------------------------------------- a character
static Json full_character(const std::string &id, bool mine, std::string &error) {
    Json body = obj({ { "external_id", id }, { "is_creator_view", mine } });
    return api("POST", API "character/v1/get_character", &body, error)["character"];
}
static bool is_mine(const std::string &id) {
    std::string error;
    Json j = api("GET", API "character/v1/get_characters_created_by_user?get_archived=false", nullptr, error);
    for (const Json &c : j["characters"].a)
        if (c["external_id"].str() == id) return true;
    return false;
}

struct CharacterScreen : Screen {
    std::string id, name, avatar;
    Json info;
    bool mine = false, working = false;
    std::shared_ptr<CharacterScreen> self() { return std::static_pointer_cast<CharacterScreen>(shared_from_this()); }
    void start() override {
        auto s = self();
        std::string cid = id;
        auto is = std::make_shared<bool>(false);
        run_job([=]() { *is = is_mine(cid); }, [=]() { s->mine = *is; s->rebuild(); });
        send("POST", API "character/v1/get_character_info", obj({ { "external_id", id } }),
             [s](const Json &j, const std::string &error) {
                 if (!j["character"].is_object() || j["character"].o.empty()) {
                     if (!s->info.is_object()) toast(error.empty() ? "Character not found." : error);
                     return;
                 }
                 s->info = j["character"];
                 s->rebuild();
             });
    }
    void build() override {
        if (!person_name(info).empty()) name = person_name(info);
        if (!info["avatar_file_name"].str().empty()) avatar = info["avatar_file_name"].str();
        title = name;
        items.push_back(Item());
        items.back().kind = Item::PROFILE;
        items.back().title = name;
        std::string chats = info["participant__num_interactions"].str();
        items.back().sub = chats.empty() ? "" : chats + " interactions";
        items.back().picture = avatar;
        auto s = self();
        button("Chat", [s]() { start_chat(s->id, s->name, s->avatar); });
        std::string book = info["lorebook_id"].str();
        if (!book.empty()) button("Lorebook", [book]() { show_lorebook(book, "", Json()); });
        button("Save character", [s]() { s->save(); });
        if (mine) button("Edit character", [s]() { s->edit(); });
        const char *parts[][2] = { { "Tagline", "title" }, { "Description", "description" }, { "Greeting", "greeting" } };
        for (auto &p : parts) {
            std::string value = info[p[1]].str();
            if (value.empty()) continue;
            header(p[0]);
            Rich r = rich(value);
            text(r.text).styles = r.styles;
        }
        std::string creator = info["user__username"].str();
        if (!creator.empty()) {
            header("Creator");
            button("@" + creator, [creator]() { show_user(creator); });
        }
    }
    void edit() {
        if (working) return;
        working = true;
        auto s = self();
        std::string cid = id;
        auto full = std::make_shared<Json>();
        auto error = std::make_shared<std::string>();
        run_job([=]() { *full = full_character(cid, true, *error); }, [=]() {
            s->working = false;
            if ((*full)["definition"].type != Json::STRING) {          // saving would erase it
                notice(error->empty() ? "Character.AI did not send the full character, so it cannot be edited safely." : *error);
                return;
            }
            if (current() == s) show_editor(*full);
        });
    }
    // the picture and a text file with everything the server shows of this character
    void save() {
        if (working) return;
        working = true;
        toast("Saving the character...");
        auto s = self();
        std::string cid = id, fallback = name, face = avatar;
        auto result = std::make_shared<std::string>();
        run_job([=]() {
            std::string error;
            Json body = obj({ { "external_id", cid } });
            Json c = api("POST", API "character/v1/get_character_info", &body, error)["character"];
            if (!c.is_object() || c.o.empty()) { *result = "Could not save this character. " + error; return; }
            if (c["definition"].str().empty()) {                      // not always in the first answer
                std::string ignored, definition = full_character(cid, is_mine(cid), ignored)["definition"].str();
                if (!definition.empty()) c.set("definition", definition);
            }
            std::string who = person_name(c).empty() ? fallback : person_name(c);
            std::string folder = save_folder(who, cid);
            std::string out = "Name: " + who + "\n";
            if (!c["user__username"].str().empty()) out += "Creator: @" + c["user__username"].str() + "\n";
            out += "Link: https://character.ai/chat/" + cid + "\n";
            const char *parts[][2] = { { "TAGLINE", "title" }, { "DESCRIPTION", "description" }, { "GREETING", "greeting" },
                                       { "DEFINITION (personality)", "definition" } };
            for (auto &p : parts) {
                std::string v = c[p[1]].str();
                out += std::string("\n=== ") + p[0] + " ===\n" +
                       (v.empty() ? "(not provided: empty, or kept private by the creator)" : v) + "\n";
            }
            if (!write_file(folder + "/character.txt", out)) { *result = "Could not write the file."; return; }
            std::string picture = c["avatar_file_name"].str().empty() ? face : c["avatar_file_name"].str(), data;
            bool got = false;
            if (!picture.empty() && picture.find("..") == std::string::npos) {
                std::string path;
                for (char ch : picture) path += ch == '/' ? "/" : net_escape(std::string(1, ch));
                for (const char *width : { "400", "200", "80" }) {
                    if (!net_public(std::string("https://characterai.io/i/") + width + "/static/avatars/" + path + "?anim=0",
                                    data, error)) continue;
                    Image image = img_decode(data);
                    std::string jpeg = img_jpeg(image, 95);
                    if (!jpeg.empty()) { got = write_file(folder + "/picture.jpg", jpeg); break; }
                }
            }
            *result = "Saved in " + folder + (got ? "" : "\n(the picture could not be downloaded)");
        }, [=]() { s->working = false; notice(*result); });
    }
};
void show_character(const std::string &id, const std::string &name, const std::string &avatar, const Json &info) {
    if (id.empty()) return;
    auto s = std::make_shared<CharacterScreen>();
    s->id = id;
    s->name = name;
    s->avatar = avatar;
    s->info = info;
    push(s);
}

// ---------------------------------------------------------------- history and model
struct HistoryScreen : Screen {
    std::string character, name, avatar;
    Json chats;
    void start() override {
        empty = "No past chats.";
        loading = true;
        auto s = std::static_pointer_cast<HistoryScreen>(shared_from_this());
        fetch(API "chats/?num_preview_turns=2&character_ids=" + character, [s](const Json &j, const std::string &error) {
            s->loading = false;
            if (j.is_null()) toast(error);
            s->chats = j["chats"];
            s->rebuild();
        });
    }
    void build() override {
        for (const Json &c : chats.a) {
            std::string label = c["name"].str();
            if (label.empty()) {
                label = c["create_time"].str().substr(0, 16);
                std::replace(label.begin(), label.end(), 'T', ' ');
            }
            Item &i = row(label.empty() ? "Chat" : label,
                          plain(c["preview_turns"].at(0)["candidates"].at(0)["raw_content"].str()));
            i.has_picture = true;
            i.picture = avatar;
            std::string chat = c["chat_id"].str(), cid = character, who = name, face = avatar;
            i.ok = [=]() { open_chat(chat, cid, who, face); };
        }
    }
};
void show_history(const std::string &character, const std::string &name, const std::string &avatar) {
    auto s = std::make_shared<HistoryScreen>();
    s->title = "History";
    s->character = character;
    s->name = name;
    s->avatar = avatar;
    push(s);
}

struct ModelScreen : Screen {
    std::string chat, now;
    std::vector<std::string> models;
    std::shared_ptr<ModelScreen> self() { return std::static_pointer_cast<ModelScreen>(shared_from_this()); }
    void start() override {
        empty = "No model to choose from.";
        loading = true;
        auto s = self();
        std::string id = chat;
        auto available = std::make_shared<Json>(), info = std::make_shared<Json>();
        auto error = std::make_shared<std::string>();
        run_job([=]() {
            std::string ignored;
            *available = api("GET", API "get-available-models", nullptr, *error);
            *info = api("GET", API "chat/" + id + "/", nullptr, ignored);
        }, [=]() {
            s->loading = false;
            if (available->is_null()) toast(*error);
            for (const Json &m : (*available)["available_models"].a) if (m.type == Json::STRING) s->models.push_back(m.s);
            s->now = (*info)["chat"]["preferred_model_type"].str();
            s->rebuild();
        });
    }
    void build() override {
        for (const std::string &m : models) {
            std::string label = m.compare(0, 11, "MODEL_TYPE_") ? m : m.substr(11);
            for (size_t i = 0; i < label.size(); i++)
                label[i] = label[i] == '_' ? ' ' : i && label[i - 1] != ' ' ? (char)std::tolower((unsigned char)label[i]) : label[i];
            Item &i = row(label);
            i.checked = m == now;
            auto s = self();
            std::string model = m;
            i.ok = [s, model]() {
                send("PATCH", API "chat/" + s->chat + "/preferred-model-type", obj({ { "preferred_model_type", model } }),
                     [s, model](const Json &j, const std::string &error) {
                         if (j.is_null()) { notice(error); return; }
                         s->now = model;
                         s->rebuild();
                     });
            };
        }
        if (!models.empty()) text("Some models may require c.ai+.");
    }
};
void show_model(const std::string &chat) {
    auto s = std::make_shared<ModelScreen>();
    s->title = "Chat model";
    s->chat = chat;
    push(s);
}
