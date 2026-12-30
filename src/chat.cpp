// One conversation and everything you can do with it.
#include <algorithm>
#include <cstdio>
#include "app.h"
#include "net.h"

#define API "https://neo.character.ai/"

struct Msg {
    bool me = false;
    std::string turn, cand, text;
    std::vector<std::pair<std::string, std::string>> cands;     // id, text
};
typedef std::shared_ptr<Msg> MsgPtr;

static Json shown_candidate(const Json &turn) {
    std::string want = turn["primary_candidate_id"].str();
    for (const Json &c : turn["candidates"].a)
        if (!want.empty() && c["candidate_id"].str() == want) return c;
    return turn["candidates"].a.empty() ? Json() : turn["candidates"].a.back();
}
static void apply_turn(Msg &m, const Json &turn) {
    for (const Json &c : turn["candidates"].a) {
        std::string id = c["candidate_id"].str();
        if (id.empty()) continue;
        size_t i = 0;
        while (i < m.cands.size() && m.cands[i].first != id) i++;
        if (i == m.cands.size()) m.cands.push_back({ id, "" });
        m.cands[i].second = c["raw_content"].str();
    }
    Json shown = shown_candidate(turn);
    m.me = turn["author"]["is_human"].truth();
    if (!turn["turn_key"]["turn_id"].str().empty()) m.turn = turn["turn_key"]["turn_id"].str();
    if (!shown["candidate_id"].str().empty()) m.cand = shown["candidate_id"].str();
    m.text = shown["raw_content"].str();
}
// one page, oldest first. Blocking.
static bool page(const std::string &chat, const std::string &token, std::vector<MsgPtr> &list, std::string &next,
                 std::string &error) {
    std::string url = API "turns/" + chat + "/";
    if (!token.empty()) url += "?next_token=" + net_escape(token);
    Json j = api("GET", url, nullptr, error);
    if (!j.is_object()) return false;
    list.clear();
    for (const Json &turn : j["turns"].a) {                   // the server sends the newest first
        MsgPtr m = std::make_shared<Msg>();
        apply_turn(*m, turn);
        list.insert(list.begin(), m);
    }
    next = list.empty() ? "" : j["meta"]["next_token"].str();
    return true;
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
// Runs one WebSocket command; on_turn gets the other side's turns, done when it returns true. Blocking.
static bool command(const Json &cmd, const std::function<bool(const std::string &, const Json &)> &on_reply,
                    std::string &error) {
    std::string why;
    bool ok = net_command(cmd.dump(), [&](const std::string &text) {
        Json reply = Json::parse(text);
        std::string name = reply["command"].str();
        if (name == "neo_error") { why = "Character.AI: " + reply["comment"].str(); return -1; }
        if (name == "filter_user_input_self_harm") {
            why = "Blocked by the safety filter. If you are struggling, please talk to someone: 988 in the US, "
                  "3114 in France.";
            return -1;
        }
        return on_reply(name, reply) ? 1 : 0;
    }, error);
    if (!why.empty()) error = why;
    return ok;
}

struct ChatScreen : Screen {
    std::string chat, character, avatar, older, lorebook, pending;
    std::vector<MsgPtr> messages;
    bool replying = false, fetching = false;
    int generation = 0;

    std::shared_ptr<ChatScreen> self() { return std::static_pointer_cast<ChatScreen>(shared_from_this()); }

    void start() override {
        empty = "No messages yet.";
        Json saved = load_saved("chat-" + chat);
        for (const Json &s : saved.a) {
            MsgPtr m = std::make_shared<Msg>();
            m->me = s["me"].truth();
            m->turn = s["turn"].str();
            m->cand = s["cand"].str();
            m->text = s["text"].str();
            for (const Json &c : s["cands"].a) m->cands.push_back({ c["id"].str(), c["text"].str() });
            messages.push_back(m);
        }
        rebuild();
        to_bottom();
        load();
        find_lorebook();
    }
    void keep() {
        Json list = Json::array();
        size_t from = messages.size() > 30 ? messages.size() - 30 : 0;
        for (size_t i = from; i < messages.size(); i++) {
            const Msg &m = *messages[i];
            if (m.turn.empty()) continue;
            Json cands = Json::array();
            for (auto &c : m.cands) cands.add(obj({ { "id", c.first }, { "text", c.second } }));
            list.add(obj({ { "me", m.me }, { "turn", m.turn }, { "cand", m.cand }, { "text", m.text }, { "cands", cands } }));
        }
        save_json("chat-" + chat, list);
    }
    void build() override {
        if (!older.empty()) {
            Item &i = text(fetching ? "Loading older messages..." : "Scroll up for older messages");
            (void)i;
        }
        for (const MsgPtr &m : messages) {
            Rich r = rich(m->text);
            items.push_back(Item());
            Item &i = items.back();
            i.kind = Item::BUBBLE;
            i.title = r.text;
            i.styles = r.styles;
            i.me = m->me;
            i.picture = avatar;
            std::weak_ptr<ChatScreen> weak = self();
            MsgPtr msg = m;
            i.hold = [weak, msg]() { if (auto s = weak.lock()) s->message_menu(msg); };
        }
    }
    // show the change; stay at the end if that is where the reader was
    void refresh(bool to_end = false) {
        bool end = to_end || scroll >= max_scroll() - 40;
        rebuild();
        if (end) to_bottom();
    }
    void load() {
        auto s = self();
        int mine = ++generation;
        loading = true;
        fetching = false;
        auto list = std::make_shared<std::vector<MsgPtr>>();
        auto next = std::make_shared<std::string>(), error = std::make_shared<std::string>();
        auto ok = std::make_shared<bool>(false);
        std::string id = chat;
        run_job([=]() { *ok = page(id, "", *list, *next, *error); }, [=]() {
            if (mine != s->generation) return;
            s->loading = false;
            if (!*ok) { toast(*error); return; }
            if (s->replying) return;
            s->messages = *list;
            s->older = *next;
            s->selected = -1;
            s->refresh(true);
            s->keep();
        });
    }
    void at_top() override {
        if (fetching || loading || replying || older.empty()) return;
        fetching = true;
        auto s = self();
        int mine = generation;
        auto list = std::make_shared<std::vector<MsgPtr>>();
        auto next = std::make_shared<std::string>(), error = std::make_shared<std::string>();
        auto ok = std::make_shared<bool>(false);
        std::string id = chat, token = older;
        run_job([=]() { *ok = page(id, token, *list, *next, *error); }, [=]() {
            if (mine != s->generation) return;
            s->fetching = false;
            if (!*ok) { toast(*error); return; }
            int before = s->height;
            s->messages.insert(s->messages.begin(), list->begin(), list->end());
            s->older = *next == token ? "" : *next;
            s->selected = -1;
            s->rebuild();
            s->scroll = std::max(0.0f, std::min(s->scroll + s->height - before, (float)s->max_scroll()));
        });
    }
    void find_lorebook() {
        auto s = self();
        auto found = std::make_shared<std::string>();
        std::string id = chat, cid = character;
        run_job([=]() {
            std::string error;
            Json j = api("GET", API "chat/" + id + "/", nullptr, error);
            *found = j["chat"]["lorebook_id"].str();
            if (found->empty()) {
                Json body = obj({ { "external_id", cid } });
                j = api("POST", API "character/v1/get_character_info", &body, error);
                *found = j["character"]["lorebook_id"].str();
            }
        }, [=]() { s->lorebook = *found; });
    }

    // ---- sending
    void send_text(const std::string &text) {
        if (replying) return;
        std::string cand = net_uuid(), turn = net_uuid();
        if (!text.empty()) {
            MsgPtr m = std::make_shared<Msg>();
            m->me = true;
            m->text = text;
            m->turn = turn;
            m->cand = cand;
            m->cands.push_back({ cand, text });
            messages.push_back(m);
        }
        MsgPtr answer = std::make_shared<Msg>();
        answer->text = "...";
        messages.push_back(answer);
        Json cmd;
        if (text.empty())
            cmd = obj({ { "command", "generate_turn" }, { "origin_id", "web-next" }, { "request_id", net_uuid() },
                        { "payload", obj({ { "chat_type", "TYPE_ONE_ON_ONE" }, { "chat_id", chat },
                                           { "character_id", character } }) } });
        else {
            Json candidates = Json::array();
            candidates.add(obj({ { "candidate_id", cand }, { "raw_content", text } }));
            Json t = obj({ { "author", obj({ { "author_id", account }, { "is_human", true }, { "name", "" } }) },
                           { "candidates", candidates }, { "primary_candidate_id", cand },
                           { "turn_key", obj({ { "chat_id", chat }, { "turn_id", turn } }) } });
            cmd = obj({ { "command", "create_and_generate_turn" }, { "origin_id", "web-next" }, { "request_id", net_uuid() },
                        { "payload", obj({ { "character_id", character }, { "num_candidates", 1 },
                                           { "previous_annotations", notes() }, { "selected_language", "" },
                                           { "tts_enabled", false }, { "user_name", "" }, { "turn", t } }) } });
        }
        refresh(true);
        auto s = self();
        run(cmd, [s, answer](const std::string &name, const Json &reply) {
            if (name != "add_turn" && name != "update_turn") return false;
            Json turn = reply["turn"];
            if (turn.is_null() || turn["author"]["is_human"].truth()) return false;
            post([s, answer, turn]() { apply_turn(*answer, turn); s->refresh(); });
            return shown_candidate(turn)["is_final"].truth();
        }, [s, text](bool ok) {
            if (ok) { count_sent(s->character, s->title, s->avatar, text); s->pending.clear(); s->keep(); }
            else s->pending = text;
        });
    }
    // on failure: says why and reloads what the server has
    void run(const Json &cmd, std::function<bool(const std::string &, const Json &)> on_reply,
             std::function<void(bool)> then = nullptr) {
        replying = true;
        generation++;                                        // drops any load still on its way
        loading = fetching = false;
        net_cancel = 0;
        auto s = self();
        auto ok = std::make_shared<bool>(false);
        auto error = std::make_shared<std::string>();
        run_job([=]() { *ok = command(cmd, on_reply, *error); }, [=]() {
            s->replying = false;
            if (then) then(*ok);
            if (!*ok) { toast(*error); s->load(); }
        });
    }
    void write() {
        if (replying) return;
        auto s = self();
        ask(title, pending, 2000, true, [s](const std::string &t) {
            std::string text = trim(t);
            if (!text.empty()) s->send_text(text);
        });
    }

    // ---- one message
    Json key_of(const Msg &m) { return obj({ { "chat_id", chat }, { "turn_id", m.turn } }); }
    void regenerate(MsgPtr m) {
        m->text = "...";
        refresh();
        count_one("regenerated");
        Json cmd = obj({ { "command", "generate_turn_candidate" }, { "origin_id", "web-next" }, { "request_id", net_uuid() },
            { "payload", obj({ { "character_id", character }, { "previous_annotations", notes() },
                               { "selected_language", "" }, { "tts_enabled", false }, { "user_name", "" },
                               { "turn_key", key_of(*m) } }) } });
        auto s = self();
        run(cmd, [s, m](const std::string &name, const Json &reply) {
            if (name != "add_turn" && name != "update_turn") return false;
            Json turn = reply["turn"];
            if (turn["candidates"].a.empty()) return false;
            Json fresh = turn["candidates"].a.back();        // the new version
            if (!fresh["candidate_id"].str().empty()) turn.set("primary_candidate_id", fresh["candidate_id"]);
            post([s, m, turn]() { apply_turn(*m, turn); s->refresh(); });
            return fresh["is_final"].truth();
        });
    }
    void show_version(MsgPtr m, size_t i) {
        if (i >= m->cands.size()) return;
        m->cand = m->cands[i].first;
        m->text = m->cands[i].second;
        refresh();
        toast("Version " + std::to_string(i + 1) + " of " + std::to_string(m->cands.size()));
        run(obj({ { "command", "update_primary_candidate" }, { "origin_id", "web-next" },
                  { "payload", obj({ { "candidate_id", m->cand }, { "turn_key", key_of(*m) } }) } }),
            [](const std::string &name, const Json &) { return name == "ok"; });
    }
    void edit(MsgPtr m) {
        if (letters(m->text) > 2000) { notice("This message is too long for the Vita keyboard."); return; }
        auto s = self();
        ask("Edit message", m->text, 2000, true, [s, m](const std::string &t) {
            std::string text = trim(t);
            if (text.empty() || s->replying) return;
            Json cmd = obj({ { "command", "edit_turn_candidate" }, { "origin_id", "web-next" }, { "request_id", net_uuid() },
                { "payload", obj({ { "turn_key", s->key_of(*m) }, { "current_candidate_id", m->cand },
                                   { "new_candidate_raw_content", text } }) } });
            m->text = text;
            s->refresh();
            s->run(cmd, [s, m](const std::string &name, const Json &reply) {
                if (name != "update_turn") return false;
                Json turn = reply["turn"];
                if (!turn.is_null()) post([s, m, turn]() { apply_turn(*m, turn); s->refresh(); });
                return true;
            });
        });
    }
    void remove(std::vector<MsgPtr> list) {
        Json ids = Json::array();
        for (auto &m : list) if (!m->turn.empty()) ids.add(m->turn);
        if (ids.a.empty() || replying) return;
        auto s = self();
        replying = true;
        generation++;
        loading = fetching = false;
        ::send("POST", API "turns/" + chat + "/remove", obj({ { "turn_ids", ids } }),
               [s, list](const Json &j, const std::string &error) {
                   s->replying = false;
                   if (j.is_null()) { toast(error); s->load(); return; }
                   for (auto &m : list)
                       s->messages.erase(std::remove(s->messages.begin(), s->messages.end(), m), s->messages.end());
                   s->selected = -1;
                   s->refresh();
                   s->keep();
               });
    }
    void message_menu(MsgPtr m) {
        size_t at = std::find(messages.begin(), messages.end(), m) - messages.begin();
        if (at >= messages.size()) return;
        bool free = !replying && !m->turn.empty(), last = at + 1 == messages.size();
        auto s = self();
        std::vector<Choice> choices;
        choices.push_back({ "Copy (select the text in the keyboard)", [m]() {
            if (letters(m->text) > 2000) toast("Only the start of this long message fits in the keyboard.");
            ask("Copy", m->text, 2000, true, nullptr);
        } });
        if (free && last && !m->me && (at > 0 || !older.empty()))     // the greeting cannot be redone
            choices.push_back({ "Regenerate", [s, m]() { s->regenerate(m); } });
        if (free && last && m->cands.size() > 1) {
            size_t v = 0;
            for (size_t i = 0; i < m->cands.size(); i++) if (m->cands[i].first == m->cand) v = i;
            if (v > 0) choices.push_back({ "Previous version", [s, m, v]() { s->show_version(m, v - 1); } });
            if (v + 1 < m->cands.size()) choices.push_back({ "Next version", [s, m, v]() { s->show_version(m, v + 1); } });
        }
        if (free && !last)
            choices.push_back({ "Rewind to here", [s, m]() {
                auto i = std::find(s->messages.begin(), s->messages.end(), m);
                if (i == s->messages.end()) return;
                std::vector<MsgPtr> after(i + 1, s->messages.end());
                confirm("Delete the " + std::to_string(after.size()) + " message(s) after this one? This cannot be undone.",
                        "Rewind", [s, after]() { s->remove(after); });
            } });
        if (free && !m->cand.empty()) choices.push_back({ "Edit", [s, m]() { s->edit(m); } });
        if (free)
            choices.push_back({ "Delete", [s, m]() {
                confirm("Delete this message?", "Delete message", [s, m]() { s->remove({ m }); });
            }, true });
        choices.push_back({ "Cancel", nullptr });
        menu("Message", choices);
    }

    // ---- the whole chat
    void save_text() {
        auto s = self();
        std::string id = chat, who = title, cid = character;
        auto result = std::make_shared<std::string>();
        toast("Saving the chat...");
        run_job([=]() {
            std::string next, token, error;
            std::vector<MsgPtr> all, list;
            bool whole = false;
            for (int pages = 0; pages < 500; pages++) {
                if (!page(id, token, list, next, error)) break;
                all.insert(all.begin(), list.begin(), list.end());
                if (next.empty() || next == token) { whole = true; break; }
                token = next;
            }
            if (all.empty()) { *result = "Could not save this chat. " + error; return; }
            std::string out = "Chat with " + who + "\n";
            if (!whole) out += "(incomplete: older messages could not be loaded)\n";
            for (auto &m : all) out += "\n" + (m->me ? std::string("You") : who) + ":\n" + m->text + "\n";
            std::string file = save_folder(who, cid) + "/chat " + id.substr(0, 8) + ".txt";
            *result = write_file(file, out) ? "Saved: " + file : "Could not write the file.";
        }, [=]() { notice(*result); });
    }
    void rename() {
        std::string id = chat;
        ask("Rename chat", "", 100, false, [id](const std::string &t) {
            std::string name = trim(t);
            if (name.empty()) return;
            ::send("PATCH", API "chat/" + id + "/update_name", obj({ { "name", name } }),
                   [](const Json &j, const std::string &error) {
                       toast(j.is_null() ? error : "Chat renamed. The name shows in Chat history.");
                   });
        });
    }
    void options() {
        auto s = self();
        std::vector<Choice> c;
        c.push_back({ "New chat", [s]() {
            if (s->replying) toast("Wait for the answer to finish.");
            else start_chat(s->character, s->title, s->avatar);
        } });
        c.push_back({ "Chat history", [s]() { show_history(s->character, s->title, s->avatar); } });
        c.push_back({ "Rename chat", [s]() { s->rename(); } });
        c.push_back({ "Chat model", [s]() { show_model(s->chat); } });
        c.push_back({ "Persona", [s]() { show_personas(s->character); } });
        c.push_back({ "Save as text file", [s]() {
            if (s->replying) toast("Wait for the answer to finish.");
            else s->save_text();
        } });
        if (!lorebook.empty()) c.push_back({ "Lorebook", [s]() { show_lorebook(s->lorebook, s->chat, Json()); } });
        c.push_back({ "Character profile", [s]() { show_character(s->character, s->title, s->avatar, Json()); } });
        c.push_back({ "Cancel", nullptr });
        menu(title, c);
    }
    std::vector<Action> actions() override {
        auto s = self();
        if (replying) return {};
        return { { 0x1000 /* triangle */, "Write", [s]() { s->write(); } },
                 { 0x8000 /* square */, "Continue", [s]() {
                      if (s->messages.empty()) s->load(); else s->send_text("");
                  } },
                 { 0x0008 /* start */, "Options", [s]() { s->options(); } } };
    }
    bool back() override {
        if (replying) { net_cancel = 1; toast("Stopped waiting."); return true; }
        keep();
        return false;
    }
};

void open_chat(const std::string &chat, const std::string &character, const std::string &name, const std::string &avatar) {
    cut_stack([](Screen *s) { return dynamic_cast<ChatScreen *>(s) != nullptr; });
    auto c = std::make_shared<ChatScreen>();
    c->chat = chat;
    c->character = character;
    c->title = name;
    c->avatar = avatar;
    push(c);
}
void start_chat(const std::string &character, const std::string &name, const std::string &avatar) {
    static bool busy;
    if (busy || character.empty()) return;
    busy = true;
    net_cancel = 0;
    std::string chat = net_uuid();
    Json cmd = obj({ { "command", "create_chat" }, { "request_id", net_uuid() },
        { "payload", obj({ { "with_greeting", true },
            { "chat", obj({ { "chat_id", chat }, { "creator_id", account }, { "visibility", "VISIBILITY_PRIVATE" },
                            { "character_id", character }, { "type", "TYPE_ONE_ON_ONE" } }) } }) } });
    auto who = std::make_shared<std::string>(name.empty() ? "Chat" : name);
    auto error = std::make_shared<std::string>();
    auto ok = std::make_shared<bool>(false);
    toast("Starting a chat...");
    run_job([=]() {
        *ok = command(cmd, [who](const std::string &n, const Json &reply) {
            if (n != "add_turn") return false;                // the greeting
            std::string from = reply["turn"]["author"]["name"].str();
            if (!from.empty()) *who = from;
            return true;
        }, *error);
    }, [=]() {
        busy = false;
        if (*ok) open_chat(chat, character, *who, avatar); else notice(*error);
    });
}
