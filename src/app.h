// What the screens share.
#pragma once
#include <memory>
#include <string>
#include "core.h"
#include "json.hpp"

#define VERSION "1.1"

typedef std::function<void(const Json &, const std::string &)> Answer;

Json obj(std::initializer_list<std::pair<const char *, Json>> fields);
// blocking: run on a job thread
Json api(const char *method, const std::string &url, const Json *body, std::string &error);
// in the background, then the answer on the drawing thread
void fetch(const std::string &url, Answer then);
void send(const char *method, const std::string &url, const Json &body, Answer then);

extern std::string account;
Json load_saved(const std::string &name);
void save_json(const std::string &name, const Json &value);

struct Rich { std::string text; std::vector<uint8_t> styles; };
Rich rich(const std::string &raw);                  // *actions*, **bold**... applied
std::string plain(const std::string &raw);          // one line, marks removed
std::string trim(const std::string &s);
size_t letters(const std::string &s);

std::string person_name(const Json &c);
Item &person_row(Screen &s, const Json &c, const std::string &sub);   // a character: opens its profile

void open_chat(const std::string &chat, const std::string &character, const std::string &name, const std::string &avatar);
void start_chat(const std::string &character, const std::string &name, const std::string &avatar);
void show_character(const std::string &id, const std::string &name, const std::string &avatar, const Json &info);
void show_user(const std::string &username);
void show_history(const std::string &character, const std::string &name, const std::string &avatar);
void show_model(const std::string &chat);
void show_personas(const std::string &character);
void show_lorebook(const std::string &id, const std::string &chat, const Json &info);
void show_lorebooks(const std::string &chat);
void show_editor(const Json &original);             // null = a new character
void show_my_characters();
void show_recap();
void show_token(bool change);
void show_main(int tab);

ScreenPtr chats_screen();
ScreenPtr for_you_screen();
ScreenPtr discover_screen();
ScreenPtr me_screen();

void count_sent(const std::string &character, const std::string &name, const std::string &avatar, const std::string &text);
void count_one(const char *what);
void count_time(int seconds);
std::string save_folder(const std::string &title, const std::string &id);
