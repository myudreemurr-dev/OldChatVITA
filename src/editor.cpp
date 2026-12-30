// Creating and editing characters, choosing a picture, and your own list.
#include <algorithm>
#include <cstring>
#include <psp2/io/dirent.h>
#include <psp2/io/stat.h>
#include "app.h"
#include "img.h"
#include "net.h"

#define API "https://neo.character.ai/"

// ---------------------------------------------------------------- choosing a picture
struct PhotoScreen : Screen {
    std::string folder;                                      // "" = the list of places
    std::function<void(const std::string &)> done;
    void build() override {
        empty = "No picture here (.jpg or .png).";
        std::vector<std::string> folders, files;
        if (folder.empty()) folders = { "ux0:picture", DATA "/pictures" };
        else {
            SceUID dir = sceIoDopen(folder.c_str());
            SceIoDirent e;
            while (dir >= 0) {
                std::memset(&e, 0, sizeof e);
                if (sceIoDread(dir, &e) <= 0) break;
                std::string name = e.d_name, full = folder + "/" + name;
                if (SCE_S_ISDIR(e.d_stat.st_mode)) folders.push_back(full);
                else {
                    std::string end = name.size() > 4 ? name.substr(name.size() - 4) : "";
                    for (char &c : end) c |= 32;
                    if (end == ".jpg" || end == ".png" || end == "jpeg") files.push_back(full);
                }
            }
            if (dir >= 0) sceIoDclose(dir);
            std::sort(folders.begin(), folders.end());
            std::sort(files.rbegin(), files.rend());         // the newest names first
        }
        auto self = std::static_pointer_cast<PhotoScreen>(shared_from_this());
        for (const std::string &f : folders) {
            row(folder.empty() ? f : f.substr(folder.size() + 1)).ok = [self, f]() { open(f, self->done); };
        }
        for (size_t i = 0; i < files.size() && i < 300; i++) {
            std::string f = files[i];
            Item &r = row(f.substr(folder.size() + 1), "Use this picture");
            r.has_picture = true;
            r.picture = f;
            r.ok = [self, f]() {
                cut_stack([](Screen *s) { return dynamic_cast<PhotoScreen *>(s) != nullptr; });
                auto done = self->done;
                done(f);
            };
        }
    }
    static void open(const std::string &folder, std::function<void(const std::string &)> done) {
        auto s = std::make_shared<PhotoScreen>();
        s->title = folder.empty() ? "Choose a photo" : folder;
        s->folder = folder;
        s->done = done;
        push(s);
    }
};

// ---------------------------------------------------------------- create or edit
struct EditorScreen : Screen {
    Json original;                                           // set when editing
    std::string name, tagline, greeting, about, definition, photo, uploaded;
    int visibility = 0;
    bool saving = false;
    std::shared_ptr<EditorScreen> self() { return std::static_pointer_cast<EditorScreen>(shared_from_this()); }
    void fill() {
        name = original["name"].str().empty() ? original["participant__name"].str() : original["name"].str();
        tagline = original["title"].str();
        greeting = original["greeting"].str();
        about = original["description"].str();
        definition = original["definition"].str();
        std::string v = original["visibility"].str();
        visibility = v == "PUBLIC" ? 2 : v == "UNLISTED" ? 1 : 0;
    }
    // the keyboard holds 2048 letters; longer texts come from a file
    void change(const char *label, std::string EditorScreen::*value, int max, const char *file) {
        auto s = self();
        std::vector<Choice> c;
        if ((int)letters(s.get()->*value) <= 2000)
            c.push_back({ "Type with the keyboard", [s, label, value, max]() {
                ask(label, (*s).*value, std::min(max, 2000), true,
                    [s, value](const std::string &t) { (*s).*value = t; s->rebuild(); });
            } });
        std::string path = std::string(DATA "/") + file;
        c.push_back({ "Load from " + path, [s, value, path]() {
            std::string text;
            if (!read_file(path, text, 200000)) { notice("Could not read " + path); return; }
            if (!text.compare(0, 3, "\xef\xbb\xbf")) text = text.substr(3);
            (*s).*value = text;
            s->rebuild();
        } });
        c.push_back({ "Clear", [s, value]() { ((*s).*value).clear(); s->rebuild(); } });
        c.push_back({ "Cancel", nullptr });
        menu(label, c);
    }
    void line(const char *label, std::string EditorScreen::*value, int max) {
        auto s = self();
        Item &i = row(label);
        i.value = plain(this->*value);
        i.ok = [s, label, value, max]() {
            ask(label, (*s).*value, max, false, [s, value](const std::string &t) { (*s).*value = trim(t); s->rebuild(); });
        };
    }
    void block(const char *label, const char *button_label, std::string EditorScreen::*value, int max, const char *file) {
        header(label);
        std::string v = this->*value;
        if (!v.empty()) text(v.size() > 700 ? plain(v) + "..." : v);
        auto s = self();
        button(button_label, [s, label, value, max, file]() { s->change(label, value, max, file); });
    }
    void build() override {
        auto s = self();
        header("Picture");
        Item &p = row(photo.empty() && original["avatar_file_name"].str().empty() ? "Choose a photo" : "Change photo",
                      "From your Vita's pictures");
        p.has_picture = true;
        p.picture = photo.empty() ? original["avatar_file_name"].str() : photo;
        p.ok = [s]() {
            PhotoScreen::open("", [s](const std::string &file) { s->photo = file; s->uploaded.clear(); s->rebuild(); });
        };
        header("Name (3 to 20 characters)");
        line("Name", &EditorScreen::name, 20);
        line("Tagline", &EditorScreen::tagline, 50);
        block("Greeting (first message)", "Write the greeting", &EditorScreen::greeting, 4096, "greeting.txt");
        block("Description", "Write the description", &EditorScreen::about, 500, "description.txt");
        block("Definition", "Write the definition", &EditorScreen::definition, 32000, "definition.txt");
        header("Who can talk to it");
        Item &v = row("Visibility");
        v.value = visibility == 2 ? "Public" : visibility == 1 ? "Unlisted" : "Private";
        v.ok = [s]() { s->visibility = (s->visibility + 1) % 3; s->rebuild(); };
        header("");
        button(original.is_object() ? "Save changes" : "Create character", [s]() { s->submit(); });
    }
    void submit() {
        if (saving) return;
        std::string n = trim(name), t = trim(tagline), g = trim(greeting), a = trim(about), d = trim(definition);
        if (letters(n) < 3 || letters(n) > 20) { notice("The name needs 3 to 20 characters."); return; }
        if (letters(g) < 3 || letters(g) > 4096) { notice("The greeting needs 3 to 4096 characters."); return; }
        if (!t.empty() && (letters(t) < 3 || letters(t) > 50)) { notice("The tagline needs 3 to 50 characters."); return; }
        if (letters(a) > 500) { notice("The description is limited to 500 characters."); return; }
        if (letters(d) > 32000) { notice("The definition is limited to 32000 characters."); return; }
        const char *who = visibility == 2 ? "PUBLIC" : visibility == 1 ? "UNLISTED" : "PRIVATE";
        saving = true;
        toast(photo.empty() ? "Saving..." : "Sending the picture...");
        auto s = self();
        std::string file = uploaded.empty() ? photo : "", done = uploaded, visible = who;
        Json before = original;
        auto avatar = std::make_shared<std::string>(done);
        auto error = std::make_shared<std::string>();
        auto character = std::make_shared<Json>();
        run_job([=]() {
            if (!file.empty()) {
                std::string data, out;
                if (!read_file(file, data)) { *error = "Could not read the picture."; return; }
                std::string jpeg = img_jpeg(img_square(img_decode(data), 400), 85);
                if (jpeg.empty()) { *error = "This picture cannot be read."; return; }
                if (!net_upload(jpeg, out, *error)) return;
                *avatar = Json::parse(out)["value"].str();
                if (avatar->empty()) { *error = "The picture was refused."; return; }
            }
            Json j;
            if (before.is_object()) {
                // everything the server sent goes back, so nothing gets erased
                Json body = Json::object();
                for (auto &f : before.o) if (!f.second.is_null()) body.set(f.first, f.second);
                body.set("name", n).set("title", t).set("greeting", g).set("description", a).set("definition", d)
                    .set("visibility", visible)
                    .set("avatar_rel_path", avatar->empty() ? before["avatar_file_name"].str() : *avatar);
                j = api("POST", API "character/v1/update_character", &body, *error);
            } else {
                Json body = obj({ { "avatar_rel_path", *avatar }, { "base_img_prompt", "" }, { "categories", Json::array() },
                    { "copyable", false }, { "default_voice_id", "" }, { "definition", d }, { "description", a },
                    { "greeting", g }, { "identifier", "id:" + net_uuid() }, { "img_gen_enabled", false }, { "name", n },
                    { "strip_img_prompt_from_msg", false }, { "title", t }, { "visibility", visible }, { "voice_id", "" } });
                j = api("POST", API "character/v1/create_character", &body, *error);
                // only after a clear refusal, so nothing gets created twice
                if (j.is_null() && error->find("(HTTP 4") != std::string::npos)
                    j = api("POST", "https://plus.character.ai/chat/character/create/", &body, *error);
            }
            *character = j["character"];
            if (!j.is_null() && !character->is_object()) *error = j["error"].str().empty() ? "Character.AI did not save it." : j["error"].str();
        }, [=]() {
            s->saving = false;
            s->uploaded = *avatar;
            if (!character->is_object()) { notice(error->empty() ? "Not saved." : *error); return; }
            toast(before.is_object() ? "Saved." : "Character created.");
            std::string id = (*character)["external_id"].str();
            std::string face = avatar->empty() ? (*character)["avatar_file_name"].str() : *avatar;
            if (current() != s) return;
            pop();
            if (!before.is_object()) show_character(id, n, face, *character);
        });
    }
};
void show_editor(const Json &original) {
    auto s = std::make_shared<EditorScreen>();
    s->original = original;
    s->title = original.is_object() ? "Edit character" : "New character";
    if (original.is_object()) s->fill();
    push(s);
}

// ---------------------------------------------------------------- your characters
struct MineScreen : Screen {
    Json list;
    void shown() override {
        empty = "You have not created a character yet.";
        loading = true;
        auto s = std::static_pointer_cast<MineScreen>(shared_from_this());
        fetch(API "character/v1/get_characters_created_by_user?get_archived=false",
              [s](const Json &j, const std::string &error) {
                  s->loading = false;
                  if (!j["characters"].is_array()) { toast(error.empty() ? "Could not load your characters." : error); return; }
                  s->list = j["characters"];
                  s->rebuild();
              });
    }
    void build() override { for (const Json &c : list.a) person_row(*this, c, plain(c["title"].str())); }
};
void show_my_characters() {
    auto s = std::make_shared<MineScreen>();
    s->title = "My characters";
    push(s);
}
