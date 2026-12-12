#pragma once

#include "compiler/gazan.hpp"

#include <istream>
#include <optional>
#include <ostream>

namespace gazan {
int runConsole(const Module& module, const std::vector<std::string>& arguments,
               std::istream& input, std::ostream& output);
struct HttpReply {
    int status = 500;
    unsigned media = 0;
    std::string body;
};
HttpReply askOllama(unsigned port, const std::string& model, const std::string& prompt);
HttpReply runRequest(const Module& module, const Method& method, const std::string& body,
                     unsigned ollamaPort, std::ostream& log);
void runLifecycle(const Module& module, HandlerKind kind, std::ostream& log);
int serve(const Module& module, unsigned port, std::ostream& log, std::ostream& errors);
std::optional<std::string> environment(const char* name);
std::string quoteJson(std::string_view text);
std::string callBot(unsigned action, const std::vector<std::string>& args);
}
