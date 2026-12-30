// HTTPS and the chat WebSocket, over libcurl. All calls block: run them off the drawing thread.
#pragma once
#include <functional>
#include <string>

extern volatile int net_cancel;                 // set to stop the call in progress

bool net_start();                               // false if the network stack could not start
void net_set_token(const std::string &token);
std::string net_uuid();
std::string net_escape(const std::string &text);

// Character.AI call with the token. body empty = none. False and why on failure.
bool net_call(const char *method, const std::string &url, const std::string &body, std::string &out, std::string &error);
// Uploads a JPEG as a character picture.
bool net_upload(const std::string &jpeg, std::string &out, std::string &error);
// A public download: the token is never sent. progress(done, total) may be empty.
bool net_public(const std::string &url, std::string &out, std::string &error,
                const std::function<void(long long, long long)> &progress = nullptr);
// One command on the chat WebSocket. handler: 1 = the answer is complete, -1 = it has set error itself.
bool net_command(const std::string &json, const std::function<int(const std::string &)> &handler, std::string &error);
