#include "vm/native.hpp"

#include <httplib.h>

#include <atomic>
#include <charconv>
#include <chrono>
#include <csignal>
#include <map>
#include <mutex>
#include <sstream>
#include <thread>

namespace gazan {
namespace {
constexpr std::array mediaTypes{"text/plain; charset=UTF-8", "text/html; charset=UTF-8",
                                "application/json; charset=UTF-8"};
constexpr unsigned maxBody = 8192;
std::atomic_bool interrupted{false};
static_assert(std::atomic_bool::is_always_lock_free);

void stopListening(int) { interrupted = 1; }

unsigned ollamaPort() {
    if (environment("GAZAN_OLLAMA") != "1") return 0;
    const auto port = environment("GAZAN_OLLAMA_PORT");
    if (!port) return 11434;
    const std::string_view text(*port);
    unsigned value = 0;
    const auto parsed = std::from_chars(text.data(), text.data() + text.size(), value);
    if (parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size() || value == 0 || value > 65535)
        throw std::runtime_error("Недопустимый порт Ollama.");
    return value;
}

void respond(httplib::Response& response, HttpReply reply) {
    response.status = reply.status;
    if (reply.status == 204 || reply.status == 205 || reply.status == 304) reply.body.clear();
    response.set_content(std::move(reply.body), mediaTypes[reply.media]);
}

bool allowedHost(const std::string& host, unsigned port) {
    const auto suffix = ":" + std::to_string(port);
    return host == "127.0.0.1" + suffix || host == "localhost" + suffix
        || (port == 80 && (host == "localhost" || host == "127.0.0.1"));
}
}

HttpReply askOllama(unsigned port, const std::string& model, const std::string& prompt) {
    const auto error = [](int status, std::string_view message) {
        return HttpReply{status, 2, "{\"error\":" + quoteJson(message) + "}"};
    };
    if (!port) return error(503, "Интеграция Ollama выключена.");
    if (prompt.find_first_not_of(" \t\r\n") == std::string::npos) return error(400, "Введите текст запроса.");

    httplib::Client client("127.0.0.1", static_cast<int>(port));
    client.set_connection_timeout(2);
    client.set_read_timeout(45);
    client.set_max_timeout(47000);
    client.set_payload_max_length(64 * 1024);
    client.set_follow_location(false);
    const auto payload = "{\"model\":" + quoteJson(model) + ",\"prompt\":" + quoteJson(prompt)
        + ",\"stream\":false,\"options\":{\"num_predict\":128}}";
    const auto result = client.Post("/api/generate", {{"Accept", "application/json"}}, payload, "application/json");
    if (!result) {
        if (result.error() == httplib::Error::Timeout || result.error() == httplib::Error::ConnectionTimeout)
            return error(504, "Ollama не ответил вовремя.");
        return error(502, "Не удалось получить ответ от Ollama.");
    }
    if (result->status != 200)
        return error(502, "Ollama не смог обработать запрос. Проверьте имя и наличие модели.");
    const auto type = result->get_header_value("Content-Type");
    if (type.substr(0, type.find(';')) != "application/json")
        return error(502, "Ollama вернул ответ неизвестного формата.");
    return {200, 2, result->body};
}

int serve(const Module& module, unsigned port, std::ostream& log, std::ostream& errors) {
    std::map<std::string, std::map<std::string, const Method*>> routes;
    for (const auto& method : module.methods) {
        if (method.kind == HandlerKind::request) {
            const auto space = method.name.find(' ');
            routes[method.name.substr(space + 1)].emplace(method.name.substr(0, space), &method);
        } else if (method.kind != HandlerKind::enable && method.kind != HandlerKind::disable) {
            throw std::runtime_error("HTTP-приложение может содержать маршруты и обработчики запуска и остановки.");
        }
    }
    if (routes.empty()) throw std::runtime_error("В модуле нет HTTP-маршрутов.");
    const auto modelPort = ollamaPort();
    httplib::Server server;
    server.new_task_queue = [] { return new httplib::ThreadPool(4, 4, 32); };
    server.set_payload_max_length(maxBody);
    server.set_read_timeout(8);
    server.set_write_timeout(8);
    server.set_keep_alive_max_count(1);
    server.set_default_headers({{"X-Content-Type-Options", "nosniff"}});
    server.set_error_handler([](const httplib::Request&, httplib::Response& response) {
        if (response.status == 413 && response.body.empty())
            respond(response, {413, 0, "Тело запроса превышает 8192 байта."});
    });
    std::mutex logLock;
    server.set_pre_routing_handler([&](const httplib::Request& request, httplib::Response& response) {
        const auto host = request.get_header_value("Host");
        if (!allowedHost(host, port) ||
            (request.has_header("Origin") && request.get_header_value("Origin") != "http://" + host)) {
            respond(response, {403, 0, "Этот сервер принимает локальные запросы."});
        } else if (auto route = routes.find(request.target.substr(0, request.target.find('?'))); route == routes.end()) {
            respond(response, {404, 0, "Маршрут не найден."});
        } else if (auto method = route->second.find(request.method); method == route->second.end()) {
            std::string allow;
            for (const auto& [name, handler] : route->second) {
                if (!allow.empty()) allow += ", ";
                allow += name;
            }
            response.set_header("Allow", allow);
            respond(response, {405, 0, "Метод не поддерживается для этого маршрута."});
        } else {
            return httplib::Server::HandlerResponse::Unhandled;
        }
        return httplib::Server::HandlerResponse::Handled;
    });
    const auto dispatch = [&](const httplib::Request& request, httplib::Response& response) {
        const auto path = request.target.substr(0, request.target.find('?'));
        if (!httplib::ws::impl::is_valid_utf8(request.body)) {
            respond(response, {400, 0, "Тело запроса должно быть в UTF-8."});
        } else {
            try {
                std::ostringstream output;
                respond(response, runRequest(module, *routes.at(path).at(request.method), request.body, modelPort, output));
                std::lock_guard lock(logLock);
                log << output.str() << std::flush;
            } catch (const std::exception& error) {
                std::lock_guard lock(logLock);
                errors << error.what() << '\n';
                respond(response, {500, 0, "Ошибка выполнения Gazan."});
            }
        }
    };
    server.Get(".*", dispatch);
    server.Post(".*", dispatch);

    if (port == 0) {
        const auto bound = server.bind_to_any_port("127.0.0.1");
        if (bound < 0) throw std::runtime_error("Не удалось открыть HTTP-порт.");
        port = static_cast<unsigned>(bound);
    } else if (!server.bind_to_port("127.0.0.1", static_cast<int>(port))) {
        throw std::runtime_error("Не удалось открыть HTTP-порт.");
    }
    runLifecycle(module, HandlerKind::enable, log);
    interrupted = 0;
    const auto previousInt = std::signal(SIGINT, stopListening);
    const auto previousTerm = std::signal(SIGTERM, stopListening);
    std::jthread watcher([&](std::stop_token stop) {
        using namespace std::chrono_literals;
        while (!stop.stop_requested()) {
            if (server.is_running()) {
                std::lock_guard lock(logLock);
                log << "Gazan HTTP: http://127.0.0.1:" << port << "/\n" << std::flush;
                break;
            }
            std::this_thread::sleep_for(20ms);
        }
        while (!stop.stop_requested() && !interrupted) std::this_thread::sleep_for(20ms);
        if (interrupted) server.stop();
    });
    const auto listened = server.listen_after_bind();
    watcher.request_stop();
    watcher.join();
    if (previousInt != SIG_ERR) std::signal(SIGINT, previousInt);
    if (previousTerm != SIG_ERR) std::signal(SIGTERM, previousTerm);
    runLifecycle(module, HandlerKind::disable, log);
    if (!listened && !interrupted) throw std::runtime_error("HTTP-сервер остановился из-за ошибки.");
    return 0;
}
}
