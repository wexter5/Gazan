#include "vm/native.hpp"

#include <algorithm>
#include <bit>
#include <cstdlib>
#include <exception>
#include <memory>
#include <limits>
#include <variant>

namespace gazan {
namespace {
struct Recipient {
    bool operator==(const Recipient&) const = default;
};
using Value = std::variant<std::monostate, std::string, std::int32_t, bool, Recipient>;

std::size_t utf16Length(std::string_view text) {
    std::size_t length = 0;
    for (unsigned char byte : text) {
        if ((byte & 0xC0) != 0x80) length += byte >= 0xF0 ? 2 : 1;
    }
    return length;
}

std::string readLine(std::istream& input) {
    std::string line;
    for (int ch; (ch = input.get()) != std::char_traits<char>::eof() && ch != '\n';) {
        if (line.size() == 32769) throw std::runtime_error("Input line exceeds 8192 UTF-16 units.");
        line.push_back(static_cast<char>(ch));
    }
    if (input.bad()) throw std::runtime_error("Could not read the input line.");
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (utf16Length(line) > 8192) throw std::runtime_error("Input line exceeds 8192 UTF-16 units.");
    return line;
}

Value add(Value left, Value right) {
    if (auto* prefix = std::get_if<std::string>(&left)) {
        const auto& suffix = std::get<std::string>(right);
        if (utf16Length(*prefix) + utf16Length(suffix) > 8192)
            throw std::runtime_error("String exceeds 8192 UTF-16 units.");
        return *prefix + suffix;
    }
    const auto sum = static_cast<std::int64_t>(std::get<std::int32_t>(left)) + std::get<std::int32_t>(right);
    if (sum < std::numeric_limits<std::int32_t>::min() || sum > std::numeric_limits<std::int32_t>::max())
        throw std::runtime_error("Integer overflow.");
    return static_cast<std::int32_t>(sum);
}

bool compare(const Value& left, const Value& right, unsigned kind) {
    if (kind <= 1) return (left == right) != (kind == 1);
    const auto a = std::get<std::int32_t>(left);
    const auto b = std::get<std::int32_t>(right);
    switch (kind) {
        case 2: return a < b;
        case 3: return a <= b;
        case 4: return a > b;
        case 5: return a >= b;
        default: throw std::logic_error("Invalid comparison.");
    }
}

void writeValue(std::ostream& output, const Value& value) {
    if (const auto* text = std::get_if<std::string>(&value)) output << *text;
    else if (const auto* number = std::get_if<std::int32_t>(&value)) output << *number;
    else output << (std::get<bool>(value) ? "истина" : "ложь");
    output << '\n' << std::flush;
}

void execute(const Module& module, const Method& method, const std::vector<std::string>& args,
             std::istream& input, std::ostream& output, int& status,
             const std::string* requestBody = nullptr, HttpReply* reply = nullptr, unsigned ollamaPort = 0) {
    std::vector<Value> locals(method.localCount);
    std::vector<Value> stack;
    const auto pop = [&]() {
        auto value = std::move(stack.back());
        stack.pop_back();
        return value;
    };
    unsigned remaining = method.kind == HandlerKind::main ? 100000 : 10000;
    unsigned logCount = 0;
    std::size_t pc = 0;
    while (pc < method.code.size()) {
        const auto [op, n, line] = method.code[pc++];
        try {
            if (remaining-- == 0) throw std::runtime_error("Instruction limit exceeded.");
            switch (op) {
                case Op::string: stack.emplace_back(module.constants[n]); break;
                case Op::integer: stack.emplace_back(std::bit_cast<std::int32_t>(n)); break;
                case Op::boolean: stack.emplace_back(n != 0); break;
                case Op::load: stack.push_back(locals[n]); break;
                case Op::store:
                case Op::assign: locals[n] = pop(); break;
                case Op::add: {
                    auto right = pop();
                    stack.push_back(add(pop(), std::move(right)));
                    break;
                }
                case Op::player: stack.emplace_back(Recipient{}); break;
                case Op::log:
                case Op::send: {
                    if (++logCount > 64) throw std::runtime_error("Исчерпан лимит сообщений.");
                    auto message = pop();
                    if (op == Op::send) pop();
                    writeValue(output, message);
                    break;
                }
                case Op::spawn:
                case Op::randomTeleport: throw std::runtime_error("Телепортация доступна только на сервере.");
                case Op::halt: return;
                case Op::requestBody: stack.emplace_back(*requestBody); break;
                case Op::reply:
                    *reply = {static_cast<int>(n >> 8), n & 255, std::get<std::string>(pop())};
                    break;
                case Op::modelReply:
                    *reply = askOllama(ollamaPort, module.constants[n], std::get<std::string>(pop()));
                    break;
                case Op::argumentCount: stack.emplace_back(static_cast<std::int32_t>(args.size())); break;
                case Op::argument: stack.emplace_back(n <= args.size() ? args[n - 1] : std::string{}); break;
                case Op::input: stack.emplace_back(readLine(input)); break;
                case Op::print: writeValue(output, pop()); break;
                case Op::exit:
                    status = std::get<std::int32_t>(pop());
                    if (status < 0 || status > 255) throw std::runtime_error("Код завершения должен быть от 0 до 255.");
                    break;
                case Op::jumpFalse:
                    if (!std::get<bool>(pop())) pc = n;
                    break;
                case Op::jump:
                case Op::loopBack: pc = n; break;
                case Op::loopStart: break;
                case Op::discard: pop(); break;
                case Op::compare: {
                    auto right = pop();
                    stack.emplace_back(compare(pop(), right, n));
                    break;
                }
                case Op::botCall: {
                    std::vector<std::string> arguments(botFunctions[n].arity);
                    for (auto arg = arguments.rbegin(); arg != arguments.rend(); ++arg)
                        *arg = std::get<std::string>(pop());
                    stack.emplace_back(callBot(n, arguments));
                    break;
                }
                default: throw std::runtime_error("Эта инструкция требует сервер GazanLoader.");
            }
        } catch (const std::exception& error) {
            throw std::runtime_error(module.name + ":" + std::to_string(line) + ": " + error.what());
        }
    }
}
}

std::optional<std::string> environment(const char* name) {
#if defined(_MSC_VER)
    char* value = nullptr;
    if (_dupenv_s(&value, nullptr, name) != 0) return std::nullopt;
    const std::unique_ptr<char, decltype(&std::free)> owned(value, std::free);
#else
    const auto* value = std::getenv(name);
#endif
    if (!value) return std::nullopt;
    return std::string(value);
}

HttpReply runRequest(const Module& module, const Method& method, const std::string& body,
                     unsigned ollamaPort, std::ostream& log) {
    HttpReply reply;
    int status = 0;
    std::istream unused(nullptr);
    execute(module, method, {}, unused, log, status, &body, &reply, ollamaPort);
    return reply;
}

void runLifecycle(const Module& module, HandlerKind kind, std::ostream& log) {
    int status = 0;
    std::istream unused(nullptr);
    for (const auto& method : module.methods)
        if (method.kind == kind) execute(module, method, {}, unused, log, status);
}

int runConsole(const Module& module, const std::vector<std::string>& arguments,
               std::istream& input, std::ostream& output) {
    const Method* entry = nullptr;
    for (const auto& method : module.methods) {
        if (method.kind == HandlerKind::request)
            throw std::runtime_error("Для HTTP-маршрутов используйте gazan serve.");
        if (method.kind == HandlerKind::main) entry = &method;
    }
    if (!entry && !arguments.empty()) {
        if (arguments.size() != 1) throw std::runtime_error("Эта сборка принимает только имя команды.");
        const auto command = std::find_if(module.methods.begin(), module.methods.end(), [&](const Method& method) {
            return method.kind == HandlerKind::command && method.name == arguments.front();
        });
        if (command == module.methods.end()) throw std::runtime_error("Неизвестная команда: " + arguments.front());
        if (!command->permission.empty()) throw std::runtime_error("Для этой команды требуется разрешение сервера.");
        entry = &*command;
    }
    int status = 0;
    for (const auto& method : module.methods)
        if (method.kind == HandlerKind::enable) execute(module, method, arguments, input, output, status);
    std::exception_ptr failure;
    try {
        if (entry) execute(module, *entry, arguments, input, output, status);
    } catch (...) {
        failure = std::current_exception();
    }
    for (const auto& method : module.methods)
        if (method.kind == HandlerKind::disable) execute(module, method, arguments, input, output, status);
    if (failure) std::rethrow_exception(failure);
    return status;
}
}
