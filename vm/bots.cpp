#include "vm/native.hpp"

#include <algorithm>
#include <memory>
#include <regex>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winhttp.h>
#else
#include <curl/curl.h>
#endif

namespace gazan {
namespace {
constexpr std::size_t maxResponse = 1024 * 1024;

bool matches(const std::string& value, const std::regex& pattern, std::size_t limit) {
    return value.size() <= limit && std::regex_match(value, pattern);
}

std::string message(std::string_view text, std::size_t limit) {
    const auto length = std::count_if(text.begin(), text.end(), [](unsigned char ch) {
        return (ch & 0xC0) != 0x80;
    });
    if (static_cast<std::size_t>(length) > limit || text.find_first_not_of(" \t\r\n") == std::string_view::npos)
        throw std::runtime_error("Message must contain between 1 and " + std::to_string(limit) + " characters.");
    return quoteJson(text);
}

std::string discordChannel(const std::string& id) {
    static const std::regex pattern("[1-9][0-9]{0,19}");
    if (!matches(id, pattern, 20)) throw std::runtime_error("Expected a Discord channel ID as text.");
    return id;
}

std::string telegramChat(const std::string& id) {
    static const std::regex channel("@[A-Za-z0-9_]{1,32}");
    static const std::regex number("-?[1-9][0-9]{0,18}");
    if (matches(id, channel, 33)) return quoteJson(id);
    if (!matches(id, number, 20)) throw std::runtime_error("Expected a Telegram chat ID or @channelusername.");
    return id;
}

std::string telegramUpdates(const std::string& offset) {
    const std::string settings = "{\"limit\":25,\"timeout\":0";
    if (offset.empty()) return settings + "}";
    static const std::regex pattern("0|[1-9][0-9]{0,18}");
    if (!matches(offset, pattern, 19)) throw std::runtime_error("Expected a non-negative Telegram update offset as text.");
    return settings + ",\"offset\":" + offset + "}";
}

struct Request {
    std::string host;
    std::string path;
    std::string agent;
    std::string authorization;
    std::string body;
};

struct Response { int status; std::string body; };
const char* connectionError = "Could not reach the Bot API.";

#ifdef _WIN32
struct CloseHandle {
    void operator()(void* handle) const { WinHttpCloseHandle(handle); }
};
using Internet = std::unique_ptr<void, CloseHandle>;

std::wstring wide(std::string_view ascii) { return {ascii.begin(), ascii.end()}; }

void check(BOOL result) {
    if (result) return;
    if (GetLastError() == ERROR_WINHTTP_TIMEOUT) throw std::runtime_error("Bot API request timed out.");
    throw std::runtime_error(connectionError);
}

Response https(const Request& request) {
    const auto agent = wide(request.agent);
    Internet session(WinHttpOpen(agent.c_str(), WINHTTP_ACCESS_TYPE_NO_PROXY, nullptr, nullptr, 0));
    check(session != nullptr);
    check(WinHttpSetTimeouts(session.get(), 5000, 5000, 10000, 10000));
    const auto host = wide(request.host);
    Internet connection(WinHttpConnect(session.get(), host.c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0));
    check(connection != nullptr);
    const auto path = wide(request.path);
    Internet http(WinHttpOpenRequest(connection.get(), request.body.empty() ? L"GET" : L"POST",
        path.c_str(), nullptr, nullptr, nullptr, WINHTTP_FLAG_SECURE));
    check(http != nullptr);
    DWORD redirects = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
    check(WinHttpSetOption(http.get(), WINHTTP_OPTION_REDIRECT_POLICY, &redirects, sizeof(redirects)));

    auto headers = std::wstring(L"Accept: application/json\r\n");
    if (!request.authorization.empty()) headers += L"Authorization: " + wide(request.authorization) + L"\r\n";
    if (!request.body.empty()) headers += L"Content-Type: application/json\r\n";
    const auto bodySize = static_cast<DWORD>(request.body.size());
    check(WinHttpSendRequest(http.get(), headers.c_str(), static_cast<DWORD>(headers.size()),
        bodySize ? const_cast<char*>(request.body.data()) : nullptr, bodySize, bodySize, 0));
    check(WinHttpReceiveResponse(http.get(), nullptr));
    DWORD status = 0;
    DWORD length = sizeof(status);
    check(WinHttpQueryHeaders(http.get(), WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
        WINHTTP_HEADER_NAME_BY_INDEX, &status, &length, WINHTTP_NO_HEADER_INDEX));
    Response response{static_cast<int>(status), {}};
    if (status < 200 || status >= 300) return response;
    char buffer[8192];
    DWORD read = 0;
    do {
        check(WinHttpReadData(http.get(), buffer, sizeof(buffer), &read));
        if (response.body.size() + read > maxResponse) throw std::runtime_error("Bot API response exceeds 1 MiB.");
        response.body.append(buffer, read);
    } while (read != 0);
    return response;
}
#else
struct CurlSession {
    CurlSession() {
        if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) throw std::runtime_error(connectionError);
    }
    ~CurlSession() { curl_global_cleanup(); }
};

std::size_t collect(char* data, std::size_t size, std::size_t count, void* context) {
    auto& body = *static_cast<std::string*>(context);
    const auto bytes = size * count;
    if (bytes > maxResponse - body.size()) return 0;
    try {
        body.append(data, bytes);
    } catch (...) {
        return 0;
    }
    return bytes;
}

Response https(const Request& request) {
    static const CurlSession session;
    std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> http(curl_easy_init(), curl_easy_cleanup);
    if (!http) throw std::runtime_error(connectionError);
    std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> headers(nullptr, curl_slist_free_all);
    const auto addHeader = [&](const std::string& value) {
        auto* next = curl_slist_append(headers.get(), value.c_str());
        if (!next) throw std::runtime_error(connectionError);
        headers.release();
        headers.reset(next);
    };
    addHeader("Accept: application/json");
    if (!request.authorization.empty()) addHeader("Authorization: " + request.authorization);
    if (!request.body.empty()) addHeader("Content-Type: application/json");
    const auto address = "https://" + request.host + request.path;
    Response response{};
    curl_easy_setopt(http.get(), CURLOPT_URL, address.c_str());
    curl_easy_setopt(http.get(), CURLOPT_USERAGENT, request.agent.c_str());
    curl_easy_setopt(http.get(), CURLOPT_HTTPHEADER, headers.get());
    curl_easy_setopt(http.get(), CURLOPT_PROXY, "");
    curl_easy_setopt(http.get(), CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(http.get(), CURLOPT_CONNECTTIMEOUT_MS, 5000L);
    curl_easy_setopt(http.get(), CURLOPT_TIMEOUT_MS, 15000L);
    curl_easy_setopt(http.get(), CURLOPT_FOLLOWLOCATION, 0L);
    curl_easy_setopt(http.get(), CURLOPT_WRITEFUNCTION, collect);
    curl_easy_setopt(http.get(), CURLOPT_WRITEDATA, &response.body);
    if (!request.body.empty()) {
        curl_easy_setopt(http.get(), CURLOPT_POSTFIELDS, request.body.data());
        curl_easy_setopt(http.get(), CURLOPT_POSTFIELDSIZE, static_cast<long>(request.body.size()));
    }
    const auto result = curl_easy_perform(http.get());
    long status = 0;
    curl_easy_getinfo(http.get(), CURLINFO_RESPONSE_CODE, &status);
    if (status >= 300) return {static_cast<int>(status), {}};
    if (result == CURLE_OPERATION_TIMEDOUT) throw std::runtime_error("Bot API request timed out.");
    if (result == CURLE_WRITE_ERROR) throw std::runtime_error("Bot API response exceeds 1 MiB.");
    if (result != CURLE_OK) throw std::runtime_error(connectionError);
    response.status = static_cast<int>(status);
    return response;
}
#endif
}

std::string quoteJson(std::string_view text) {
    constexpr std::string_view hex = "0123456789abcdef";
    std::string result(1, '"');
    for (unsigned char ch : text) {
        if (ch == '"' || ch == '\\') result += '\\';
        if (ch < 32) {
            result += "\\u00";
            result += hex[ch >> 4];
            result += hex[ch & 15];
        } else {
            result += static_cast<char>(ch);
        }
    }
    return result + '"';
}

std::string callBot(unsigned action, const std::vector<std::string>& args) {
    const bool discord = action < 3;
    const auto* variable = discord ? "GAZAN_DISCORD_BOT_TOKEN" : "GAZAN_TELEGRAM_BOT_TOKEN";
    const auto token = environment(variable).value_or("");
    static const std::regex discordToken("[A-Za-z0-9._-]{1,256}");
    static const std::regex telegramToken("[0-9]{1,20}:[A-Za-z0-9_-]{1,256}");
    if (!matches(token, discord ? discordToken : telegramToken, 277))
        throw std::runtime_error(std::string("Set ") + variable + " to a valid bot token.");

    Request request;
    if (discord) {
        request.host = "discord.com";
        request.path = "/api/v10";
        request.agent = "DiscordBot (https://github.com/wexter5/Gazan, 0.8.0)";
        request.authorization = "Bot " + token;
    } else {
        request.host = "api.telegram.org";
        request.path = "/bot" + token;
        request.agent = "Gazan (https://github.com/wexter5/Gazan, 0.8.0)";
    }
    switch (action) {
        case 0: request.path += "/users/@me"; break;
        case 1:
            request.path += "/channels/" + discordChannel(args[0]) + "/messages";
            request.body = "{\"content\":" + message(args[1], 2000) + ",\"allowed_mentions\":{\"parse\":[]}}";
            break;
        case 2: request.path += "/channels/" + discordChannel(args[0]) + "/messages?limit=25"; break;
        case 3: request.path += "/getMe"; break;
        case 4:
            request.path += "/sendMessage";
            request.body = "{\"chat_id\":" + telegramChat(args[0]) + ",\"text\":" + message(args[1], 4096) + "}";
            break;
        case 5:
            request.path += "/getUpdates";
            request.body = telegramUpdates(args[0]);
            break;
        default: throw std::logic_error("Unknown bot operation.");
    }
    auto response = https(request);
    if (response.status < 200 || response.status >= 300)
        throw std::runtime_error(std::string(discord ? "Discord" : "Telegram") + " Bot API returned HTTP "
            + std::to_string(response.status) + ".");
    return std::move(response.body);
}
}
