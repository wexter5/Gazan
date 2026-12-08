#include "compiler/gazan.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <climits>
#include <regex>
#include <set>

namespace gazan {
namespace {
constexpr std::size_t maxFile = 1024 * 1024;
[[noreturn]] void invalid() { throw std::runtime_error("GZ2001: повреждённый или несовместимый файл GAZC."); }

class Reader {
public:
    explicit Reader(std::istream& stream) : stream(stream) {}
    std::uint32_t number(unsigned bytes) {
        std::uint32_t value = 0;
        for (unsigned i = 0; i < bytes; ++i) {
            const auto next = stream.get();
            if (next == std::char_traits<char>::eof() || ++size > maxFile) invalid();
            value = (value << 8) | static_cast<unsigned char>(next);
        }
        return value;
    }
    std::string string() {
        const auto length = number(2);
        if (length > 8192 || size + length > maxFile) invalid();
        std::string value(length, '\0');
        if (!stream.read(value.data(), length)) invalid();
        size += length;
        // A quoted string escapes ASCII syntax so the source lexer can validate UTF-8.
        std::string quoted = "\"";
        for (const auto ch : value) {
            switch (ch) {
                case '\\': case '"': quoted.push_back('\\'); quoted.push_back(ch); break;
                case '\n': quoted += "\\n"; break;
                default: quoted.push_back(ch); break;
            }
        }
        quoted += '"';
        try { lex(quoted); } catch (const Diagnostic&) { invalid(); }
        return value;
    }
private:
    std::istream& stream;
    std::size_t size = 0;
};

void number(std::ostream& out, std::uint32_t value, unsigned bytes) {
    while (bytes != 0) out.put(static_cast<char>((value >> (8 * --bytes)) & 255));
}
void string(std::ostream& out, const std::string& value) {
    if (value.size() > 8192) invalid();
    number(out, static_cast<std::uint32_t>(value.size()), 2);
    out.write(value.data(), value.size());
}
void table(std::ostream& out, const std::vector<std::string>& values) {
    number(out, static_cast<std::uint32_t>(values.size()), 2);
    for (const auto& value : values) string(out, value);
}
std::vector<std::string> table(Reader& in, std::uint32_t max) {
    auto count = in.number(2);
    if (count > max) invalid();
    std::vector<std::string> values;
    while (count-- > 0) values.push_back(in.string());
    return values;
}

void verify(const Module& module, const Method& method) {
    std::vector<Type> locals(method.localCount, Type::infer);
    std::vector<Type> stack;
    const auto pop = [&]() {
        if (stack.empty()) invalid();
        const auto type = stack.back();
        stack.pop_back();
        return type;
    };
    bool hasTeleport = false;
    bool hasReply = false;
    for (std::size_t i = 0; i < method.code.size(); ++i) {
        const auto [op, argument, line] = method.code[i];
        if (!line || line > INT32_MAX || (op >= Op::player && op != Op::reply && op != Op::modelReply && op != Op::argument && argument != 0)) invalid();
        switch (op) {
            case Op::string:
                if (argument >= module.constants.size()) invalid();
                stack.push_back(Type::string);
                break;
            case Op::integer: stack.push_back(Type::integer); break;
            case Op::boolean:
                if (argument > 1) invalid();
                stack.push_back(Type::boolean);
                break;
            case Op::load:
                if (argument >= locals.size() || locals[argument] == Type::infer) invalid();
                stack.push_back(locals[argument]);
                break;
            case Op::store:
                if (argument >= locals.size() || locals[argument] != Type::infer) invalid();
                locals[argument] = pop();
                break;
            case Op::player:
                if (method.kind != HandlerKind::command && method.kind != HandlerKind::join) invalid();
                stack.push_back(Type::player);
                break;
            case Op::add: {
                const auto right = pop();
                if (pop() != right || (right != Type::string && right != Type::integer)) invalid();
                stack.push_back(right);
                break;
            }
            case Op::log:
                if (pop() != Type::string) invalid();
                break;
            case Op::send:
                if (pop() != Type::string || pop() != Type::player) invalid();
                break;
            case Op::spawn:
            case Op::randomTeleport:
                if (module.version < 2 || method.kind != HandlerKind::command || hasTeleport) invalid();
                if (op == Op::randomTeleport && pop() != Type::integer) invalid();
                hasTeleport = true;
                break;
            case Op::requestBody:
                if (module.version < 3 || method.kind != HandlerKind::request) invalid();
                stack.push_back(Type::string);
                break;
            case Op::reply:
            case Op::modelReply:
                if (module.version < 3 || method.kind != HandlerKind::request || hasReply
                    || pop() != Type::string) invalid();
                if (op == Op::reply) {
                    if ((argument >> 8) < 200 || (argument >> 8) > 599 || (argument & 255) > 2) invalid();
                } else if (argument >= module.constants.size() || !validModel(module.constants[argument])) invalid();
                hasReply = true;
                break;
            case Op::argumentCount:
            case Op::argument:
            case Op::input:
            case Op::print:
            case Op::exit:
                if (module.version < 4 || method.kind != HandlerKind::main) invalid();
                if (op == Op::argumentCount) stack.push_back(Type::integer);
                else if (op == Op::argument || op == Op::input) {
                    if (op == Op::argument && (argument == 0 || argument > 65535)) invalid();
                    stack.push_back(Type::string);
                } else if (op == Op::print) {
                    if (pop() == Type::player) invalid();
                } else if (pop() != Type::integer || !stack.empty() || i + 2 != method.code.size()) invalid();
                break;
            case Op::halt:
                if (!stack.empty() || i + 1 != method.code.size()) invalid();
                break;
            default: invalid();
        }
        if (stack.size() > 64) invalid();
    }
    if (method.code.empty() || method.code.back().op != Op::halt
        || (method.kind == HandlerKind::request && !hasReply)) invalid();
}
}

bool validRoute(std::string_view route) {
    if (route.starts_with("GET ")) route.remove_prefix(4);
    else if (route.starts_with("POST ")) route.remove_prefix(5);
    else return false;
    return !route.empty() && route.front() == '/' && route.size() <= 240
        && std::all_of(route.begin(), route.end(), [](char ch) {
            return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9')
                || ch == '/' || ch == '-' || ch == '_' || ch == '.';
        });
}

bool validModel(std::string_view model) {
    static const std::regex name("[a-zA-Z0-9][a-zA-Z0-9_./:-]{0,80}");
    return std::regex_match(model.begin(), model.end(), name);
}

bool validCommand(const std::string& name, const std::string& permission) {
    // Each group matches one ASCII or lowercase Russian scalar value.
    static const std::regex label(R"(([a-z0-9_-]|\xD0[\xB0-\xBF]|\xD1[\x80-\x8F\x91]){1,32})");
    static const std::regex node("[a-z0-9_.-]{1,128}");
    return std::regex_match(name, label) && (permission.empty() || std::regex_match(permission, node));
}

void write(std::ostream& out, const Module& module) {
    number(out, 0x47415A43, 4);
    number(out, module.version, 2);
    string(out, module.name);
    string(out, module.package);
    table(out, module.imports);
    table(out, module.constants);
    number(out, static_cast<std::uint32_t>(module.methods.size()), 2);
    for (const auto& method : module.methods) {
        verify(module, method);
        number(out, static_cast<std::uint8_t>(method.kind), 1);
        string(out, method.name);
        string(out, method.permission);
        number(out, method.localCount, 2);
        number(out, static_cast<std::uint32_t>(method.code.size()), 2);
        for (const auto& [op, operand, line] : method.code) {
            number(out, static_cast<std::uint8_t>(op), 1);
            number(out, operand, 4);
            number(out, line, 4);
        }
    }
    if (!out) throw std::runtime_error("GZ2002: ошибка записи GAZC.");
}

Module read(std::istream& in) {
    Reader reader(in);
    if (reader.number(4) != 0x47415A43) invalid();
    const auto version = reader.number(2);
    if (version < 1 || version > 4) invalid();
    Module module{reader.string(), reader.string(), table(reader, 32), table(reader, 4096), {},
        static_cast<std::uint16_t>(version)};
    if (module.name.empty()) invalid();
    auto methods = reader.number(2);
    if (methods > 128) invalid();
    std::set<std::pair<HandlerKind, std::string>> seen;
    while (methods-- > 0) {
        const auto kind = reader.number(1);
        if (kind > (version >= 4 ? 5u : version >= 3 ? 4u : 3u)) invalid();
        Method method{static_cast<HandlerKind>(kind), reader.string(), reader.string(),
            static_cast<std::uint16_t>(reader.number(2)), {}};
        if (method.kind == HandlerKind::command) {
            if (!validCommand(method.name, method.permission)) invalid();
        } else if (method.kind == HandlerKind::request) {
            if (!validRoute(method.name) || !method.permission.empty()) invalid();
        } else if (!method.name.empty() || !method.permission.empty()) invalid();
        auto count = reader.number(2);
        if (count > 4096 || method.localCount > 512 || !seen.emplace(method.kind, method.name).second) invalid();
        while (count-- > 0)
            method.code.push_back({static_cast<Op>(reader.number(1)), reader.number(4), reader.number(4)});
        verify(module, method);
        module.methods.push_back(std::move(method));
    }
    if (in.peek() != std::char_traits<char>::eof() || in.bad()) invalid();
    return module;
}

void inspect(std::ostream& out, const Module& module) {
    static constexpr std::array names{"", "STRING", "INTEGER", "BOOLEAN", "LOAD", "STORE",
        "PLAYER", "ADD", "LOG", "SEND", "HALT", "SPAWN", "RANDOM_TELEPORT", "REQUEST_BODY", "REPLY", "MODEL_REPLY", "ARG_COUNT", "ARG", "READ_LINE", "PRINT", "EXIT"};
    static constexpr std::array kinds{"включение", "выключение", "команда", "вход игрока", "HTTP-маршрут", "запуск"};
    out << "GAZC " << module.version << " — " << module.name << '\n';
    for (const auto& method : module.methods) {
        out << kinds[static_cast<unsigned>(method.kind)] << ' ' << method.name << '\n';
        for (const auto& [op, operand, line] : method.code) {
            out << "  " << line << "  " << names[static_cast<unsigned>(op)];
            if (op == Op::integer) out << ' ' << std::bit_cast<std::int32_t>(operand);
            else if (op <= Op::store || op == Op::modelReply || op == Op::argument) out << ' ' << operand;
            else if (op == Op::reply) out << ' ' << (operand >> 8) << ' ' << (operand & 255);
            out << '\n';
        }
    }
}
}
