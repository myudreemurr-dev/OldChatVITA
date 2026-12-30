#include <cstdio>
#include <ctime>
#include "app.h"
#include "net.h"
extern "C" {
#include "md.h"
}

std::string account;

Json obj(std::initializer_list<std::pair<const char *, Json>> fields) {
    Json j = Json::object();
    for (auto &f : fields) j.set(f.first, f.second);
    return j;
}
Json api(const char *method, const std::string &url, const Json *body, std::string &error) {
    std::string out;
    if (!net_call(method, url, body ? body->dump() : "", out, error)) return Json();
    Json j = Json::parse(out);
    if (j.is_null()) {
        if (std::string(method) != "GET") return Json::object();
        error = "Unexpected answer.";
    }
    return j;
}
static void request(const char *method, const std::string &url, std::shared_ptr<Json> body, Answer then) {
    auto j = std::make_shared<Json>();
    auto error = std::make_shared<std::string>();
    std::string how = method;
    run_job([=]() { *j = api(how.c_str(), url, body.get(), *error); }, [=]() { then(*j, *error); });
}
void fetch(const std::string &url, Answer then) { request("GET", url, nullptr, then); }
void send(const char *method, const std::string &url, const Json &body, Answer then) {
    request(method, url, body.is_null() ? nullptr : std::make_shared<Json>(body), then);
}

static std::string saved_path(const std::string &name) {
    std::string file = account + "-" + name;
    for (char &c : file) if (c == '/' || c == ':') c = '_';
    return DATA "/cache/" + file + ".json";
}
Json load_saved(const std::string &name) {
    std::string text;
    if (!read_file(saved_path(name), text)) return Json();
    return Json::parse(text);
}
void save_json(const std::string &name, const Json &value) { write_file(saved_path(name), value.dump()); }

Rich rich(const std::string &raw) {
    std::vector<uint16_t> in;
    for (size_t i = 0; i < raw.size();) {
        uint32_t c;
        i = utf8_next(raw, i, c);
        if (c < 0x10000) in.push_back((uint16_t)c);
        else {
            in.push_back((uint16_t)(0xD800 + ((c - 0x10000) >> 10)));
            in.push_back((uint16_t)(0xDC00 + ((c - 0x10000) & 0x3FF)));
        }
    }
    std::vector<uint16_t> out(in.size() + 1);
    std::vector<uint8_t> style(in.size() + 1);
    size_t n = in.empty() ? 0 : md_parse(in.data(), in.size(), out.data(), style.data());
    Rich r;
    for (size_t i = 0; i < n; i++) {
        uint32_t c = out[i];
        uint8_t s = style[i];
        if (c >= 0xD800 && c < 0xDC00 && i + 1 < n && out[i + 1] >= 0xDC00 && out[i + 1] < 0xE000)
            c = 0x10000 + ((c - 0xD800) << 10) + (out[++i] - 0xDC00);
        if (c < 0x80) r.text += (char)c;
        else if (c < 0x800) { r.text += (char)(0xC0 | c >> 6); r.text += (char)(0x80 | (c & 63)); }
        else if (c < 0x10000) {
            r.text += (char)(0xE0 | c >> 12); r.text += (char)(0x80 | (c >> 6 & 63)); r.text += (char)(0x80 | (c & 63));
        } else {
            r.text += (char)(0xF0 | c >> 18); r.text += (char)(0x80 | (c >> 12 & 63));
            r.text += (char)(0x80 | (c >> 6 & 63)); r.text += (char)(0x80 | (c & 63));
        }
        r.styles.resize(r.text.size(), s);
    }
    return r;
}
std::string plain(const std::string &raw) {
    std::string s = rich(raw.substr(0, 600)).text;
    for (char &c : s) if (c == '\n' || c == '\r' || c == '\t') c = ' ';
    return s;
}
std::string trim(const std::string &s) {
    size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}
size_t letters(const std::string &s) {
    size_t n = 0;
    for (unsigned char c : s) if ((c & 0xC0) != 0x80) n++;
    return n;
}
std::string person_name(const Json &c) {
    std::string n = c["participant__name"].str();
    return n.empty() ? c["name"].str() : n;
}
Item &person_row(Screen &s, const Json &c, const std::string &sub) {
    Item &i = s.row(person_name(c), sub);
    i.has_picture = true;
    i.picture = c["avatar_file_name"].str();
    std::string id = c["external_id"].str(), name = i.title, avatar = i.picture;
    Json info = c;
    i.ok = [=]() { show_character(id, name, avatar, info); };
    return i;
}
std::string save_folder(const std::string &title, const std::string &id) {
    std::string safe;
    for (size_t i = 0; i < title.size() && letters(safe) < 40;) {
        uint32_t c;
        size_t next = utf8_next(title, i, c);
        if (c < 32 || std::string("/\\:?*\"<>|.").find((char)(c < 128 ? c : 'a')) != std::string::npos) safe += ' ';
        else safe.append(title, i, next - i);
        i = next;
    }
    safe = trim(safe);
    if (safe.empty()) safe = "character";
    make_dir(DATA "/saved");
    std::string folder = DATA "/saved/" + safe + " " + id.substr(0, 6);
    make_dir(folder);
    return folder;
}

// ---- numbers for the hidden recap, kept on this console only
static Json stats() {
    Json d = load_saved("stats");
    if (!d.is_object()) d = Json::object();
    if (d["since"].is_null()) {
        char day[16];
        time_t now = time(nullptr);
        std::strftime(day, sizeof day, "%d/%m/%Y", localtime(&now));
        d.set("since", day);
    }
    return d;
}
void count_one(const char *what) {
    if (account.empty()) return;
    Json d = stats();
    d.set(what, d[what].num() + 1);
    save_json("stats", d);
}
void count_time(int seconds) {
    if (account.empty()) return;
    Json d = stats();
    d.set("seconds", d["seconds"].num() + seconds);
    save_json("stats", d);
}
void count_sent(const std::string &character, const std::string &name, const std::string &avatar, const std::string &text) {
    if (character.empty()) return;
    Json d = stats();
    if (text.empty()) d.set("continued", d["continued"].num() + 1);
    else {
        long long n = (long long)letters(text);
        d.set("sent", d["sent"].num() + 1);
        d.set("letters", d["letters"].num() + n);
        if (n > d["longest"].num()) d.set("longest", n);
        time_t now = time(nullptr);
        int hour = localtime(&now)->tm_hour;
        Json hours = d["hours"].is_array() ? d["hours"] : Json::array();
        while (hours.a.size() < 24) hours.add(0);
        hours.a[hour] = Json(hours.a[hour].num() + 1);
        d.set("hours", hours);
    }
    Json all = d["characters"].is_object() ? d["characters"] : Json::object();
    all.set(character, obj({ { "name", name }, { "avatar", avatar }, { "n", all[character]["n"].num() + 1 } }));
    d.set("characters", all);
    save_json("stats", d);
}
