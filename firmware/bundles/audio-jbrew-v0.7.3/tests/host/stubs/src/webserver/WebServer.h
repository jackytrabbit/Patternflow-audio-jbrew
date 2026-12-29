// Host-side stub of the vendored WebServer: routes, args, and the last reply.
#pragma once
#include <Arduino.h>
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

#define HTTP_GET 1
#define HTTP_POST 2

struct WebServer {
  std::map<std::string, std::string> args;
  std::vector<std::pair<std::string, std::pair<int, std::function<void()>>>> routes;
  std::vector<std::string> headers;
  int lastCode = 0;
  std::string lastType;
  std::string lastBody;
  int sends = 0;

  void on(const char* uri, int method, std::function<void()> fn) {
    routes.push_back({uri, {method, fn}});
  }
  bool hasArg(const char* k) { return args.count(k ? k : "") > 0; }
  String arg(const char* k) {
    auto it = args.find(k ? k : "");
    return String(it == args.end() ? std::string() : it->second);
  }
  void sendHeader(const char* k, const char* v) { headers.push_back(std::string(k) + ": " + v); }
  void send(int code, const char* type, const String& body) {
    lastCode = code;
    lastType = type ? type : "";
    lastBody = body.c_str();
    sends++;
  }
  void send(int code, const char* type, const char* body) {
    lastCode = code;
    lastType = type ? type : "";
    lastBody = body ? body : "";
    sends++;
  }
  void clearReply() {
    lastCode = 0;
    lastType.clear();
    lastBody.clear();
    headers.clear();
    args.clear();
    sends = 0;
  }
  bool dispatch(const char* uri, int method) {
    for (auto& r : routes) {
      if (r.first == uri && r.second.first == method) {
        r.second.second();
        return true;
      }
    }
    return false;
  }
};
