// HTTPS and the chat WebSocket, over libcurl + mbedTLS. All calls block: run them off the drawing thread.
#pragma once
#include <functional>
#include <string>

extern volatile int net_cancel;                 // set to stop the call in progress

bool net_start();                               // false if the network could not start
void net_stop();
void net_set_token(const std::string &token);
std::string net_uuid();
std::string net_escape(const std::string &text);
// Character.AI call with the token. body empty = none. False and why on failure.
bool net_call(const char *method, const std::string &url, const std::string &body, std::string &out, std::string &error);
// One command on the chat WebSocket. handler: 1 = the answer is complete, -1 = it has set error itself.
bool net_command(const std::string &json, const std::function<int(const std::string &)> &handler, std::string &error);
