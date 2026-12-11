#include "compiler/gazan.hpp"

#include <algorithm>
#include <bit>
#include <charconv>
#include <cmath>
#include <set>
#include <unordered_map>

namespace gazan {
namespace {
struct Local { Type type; std::uint32_t slot; };
using StringPool = std::unordered_map<std::string_view, std::uint32_t>;

std::string typeName(Type type) {
    switch (type) {
        case Type::string: return "строка";
        case Type::integer: return "целое";
        case Type::boolean: return "логическое";
        case Type::player: return "Игрок";
        case Type::java: return "значение Java";
        default: return "пусть";
    }
}

class Emitter {
public:
    Emitter(Module& module, StringPool& strings, const Handler& handler, bool plugin, bool english)
        : module(module), strings(strings), handler(handler), plugin(plugin), english(english),
          method{handler.kind, handler.name.text, handler.permission, 0, {}} {}

    Method run() {
        for (const auto& parameter : handler.parameters) {
            if (!parameters.emplace(parameter.text, static_cast<std::uint32_t>(parameters.size())).second)
                throw Diagnostic(parameter.position, "GZ1003: duplicate parameter.");
        }
        statements(handler.statements);
        if (handler.kind == HandlerKind::request && !hasReply)
            throw Diagnostic(handler.name.position, "GZ1003: HTTP-маршрут должен отправить ответ.");
        method.localCount = static_cast<std::uint16_t>(nextSlot);
        emit(Op::halt, 0, handler.name);
        if (!hasBranches) foldConstants(method.code);
        return std::move(method);
    }

private:
    Module& module;
    StringPool& strings;
    const Handler& handler;
    bool plugin;
    bool english;
    Method method;
    std::unordered_map<std::string, Local> locals;
    std::unordered_map<std::string, std::uint32_t> parameters;
    std::uint32_t nextSlot = 0;
    bool hasTeleport = false;
    bool hasReply = false;
    bool exited = false;
    bool hasBranches = false;

    void statements(const std::vector<Statement>& body) {
        for (const auto& statement : body) {
            if (exited) throw Diagnostic(statement.name.position, "GZ1003: после завершения программы есть инструкции.");
            if (statement.kind == StatementKind::spawn || statement.kind == StatementKind::randomTeleport) {
                if (handler.kind != HandlerKind::command || hasTeleport)
                    throw Diagnostic(statement.name.position, "GZ1003: телепортация допускается один раз в команде.");
                if (statement.kind == StatementKind::randomTeleport) {
                    requireType(Type::integer, expression(statement.expression), statement.expression.terms.front().token);
                    emit(Op::randomTeleport, 0, statement.name);
                } else {
                    emit(Op::spawn, 0, statement.name);
                }
                hasTeleport = true;
                if (module.version < 2) module.version = 2;
                continue;
            }
            const auto& first = statement.expression.terms.front().token;
            bool javaSend = false;
            if (statement.kind == StatementKind::send) {
                if (statement.name.text == "отправитель" && handler.kind == HandlerKind::command)
                    emit(Op::player, 0, statement.name);
                else {
                    const auto receiver = term(Term{statement.name, TermKind::atom, {}});
                    javaSend = receiver == Type::java;
                    if (!javaSend) requireType(Type::player, receiver, statement.name);
                }
            }
            const auto type = expression(statement.expression);
            if (statement.kind == StatementKind::define) {
                if (statement.type != Type::infer) requireType(statement.type, type, first);
                if (statement.name.text == "отправитель" || statement.name.text == "журнал"
                    || statement.name.text == handler.eventVariable || locals.contains(statement.name.text)
                    || parameters.contains(statement.name.text))
                    throw Diagnostic(statement.name.position, "GZ1003: имя уже занято.");
                if (nextSlot == 512)
                    throw Diagnostic(statement.name.position, "GZ1005: слишком много переменных.");
                const auto slot = nextSlot++;
                locals.emplace(statement.name.text, Local{type, slot});
                emit(Op::store, slot, statement.name);
            } else if (statement.kind == StatementKind::evaluate || statement.kind == StatementKind::result) {
                serverOnly(statement.name);
                if (statement.kind == StatementKind::result && handler.kind != HandlerKind::callback)
                    throw Diagnostic(statement.name.position, "GZ1003: «вернуть» доступно только в «при вызове».");
                javaValue(type, first);
                emit(statement.kind == StatementKind::result ? Op::result : Op::discard, 0, statement.name);
            } else if (statement.kind == StatementKind::condition) {
                if (!english || handler.kind != HandlerKind::main) serverOnly(statement.name);
                else module.version = 7;
                if (type != Type::java) requireType(Type::boolean, type, first);
                hasBranches = true;
                const auto skip = jump(Op::jumpFalse, statement.name);
                scoped(statement.yes);
                if (statement.no.empty()) {
                    target(skip);
                } else {
                    const auto end = jump(Op::jump, statement.name);
                    target(skip);
                    scoped(statement.no);
                    target(end);
                }
            } else if (statement.kind == StatementKind::print || statement.kind == StatementKind::exit) {
                if (handler.kind != HandlerKind::main)
                    throw Diagnostic(statement.name.position, "GZ1003: действие доступно в «при запуске».");
                if (statement.kind == StatementKind::print) {
                    if (type == Type::player)
                        throw Diagnostic(first.position, "GZ1004: можно напечатать строку, целое или логическое значение.");
                    emit(Op::print, 0, statement.name);
                } else {
                    requireType(Type::integer, type, first);
                    emit(Op::exit, 0, statement.name);
                    exited = true;
                }
            } else if (statement.kind == StatementKind::reply || statement.kind == StatementKind::modelReply) {
                if (handler.kind != HandlerKind::request || hasReply)
                    throw Diagnostic(statement.name.position, "GZ1003: допускается ровно один ответ в HTTP-маршруте.");
                requireType(Type::string, type, first);
                if (statement.kind == StatementKind::modelReply) {
                    if (!validModel(statement.name.text))
                        throw Diagnostic(statement.name.position, "GZ1002: недопустимое имя модели.");
                    emit(Op::modelReply, intern(statement.name), statement.name);
                } else {
                    emit(Op::reply, statement.operand, statement.name);
                }
                hasReply = true;
            } else {
                if (javaSend) {
                    if (type != Type::java) requireType(Type::string, type, first);
                    emit(Op::javaCall, (intern(Token{TokenKind::word, "sendMessage", first.position}) << 8) | 1, first);
                    emit(Op::discard, 0, first);
                } else {
                    if (type != Type::java) requireType(Type::string, type, first);
                    emit(statement.kind == StatementKind::log ? Op::log : Op::send, 0, first);
                }
            }
        }
    }

    void scoped(const std::vector<Statement>& body) {
        for (const auto& statement : body)
            if (statement.kind == StatementKind::exit)
                throw Diagnostic(statement.name.position, "GZ1003: exit must be the final statement of on start.");
        auto outer = locals;
        statements(body);
        locals = std::move(outer);
    }
    std::size_t jump(Op op, const Token& token) {
        emit(op, 0, token);
        return method.code.size() - 1;
    }
    void target(std::size_t branch) {
        method.code[branch].operand = static_cast<std::uint32_t>(method.code.size());
    }
    void serverOnly(const Token& token) {
        if (!plugin || handler.kind == HandlerKind::main || handler.kind == HandlerKind::request)
            throw Diagnostic(token.position, "GZ1003: требуется «наследует Плагин».");
        module.version = std::max<std::uint16_t>(module.version, 5);
    }
    void javaValue(Type type, const Token& token) {
        if (type == Type::player)
            throw Diagnostic(token.position, "GZ1004: для Java используйте «вызвавший» или объект события.");
    }
    int context(std::string_view name) const {
        if (name == "сервер" || (english && name == "server")) return 0;
        if (name == "плагин" || (english && name == "plugin")) return 1;
        if (name == "состояние" || (english && name == "state")) return 2;
        if ((name == "вызвавший" || (english && name == "sender")) && handler.kind == HandlerKind::command) return 3;
        if ((name == "аргументы" || (english && name == "args")) && (handler.kind == HandlerKind::command || handler.kind == HandlerKind::callback)) return 4;
        if ((name == "событие" || name == handler.eventVariable) && handler.kind == HandlerKind::event) return 5;
        if ((name == "методЯва" || (english && name == "javaMethod")) && handler.kind == HandlerKind::callback) return 6;
        if (name == "службы" || (english && name == "services")) return 7;
        if ((name == "этот" || (english && name == "this")) && handler.kind == HandlerKind::callback && handler.name.text.find('.') != std::string::npos) return 8;
        return -1;
    }

    void emit(Op op, std::uint32_t value, const Token& token) {
        if (method.code.size() == 4096)
            throw Diagnostic(token.position, "GZ1005: обработчик превышает 4096 инструкций.");
        method.code.push_back({op, value, token.position.line});
    }
    void requireType(Type expected, Type actual, const Token& token) {
        if (expected != actual)
            throw Diagnostic(token.position, "GZ1004: ожидался тип «" + typeName(expected)
                + "», получен «" + typeName(actual) + "».");
    }
    Type load(const Token& token) {
        const auto it = locals.find(token.text);
        if (it == locals.end())
            throw Diagnostic(token.position, "GZ1003: неизвестное имя «" + token.text + "».");
        emit(Op::load, it->second.slot, token);
        return it->second.type;
    }
    std::uint32_t intern(const Token& token) {
        if (token.text.size() > 8192)
            throw Diagnostic(token.position, "GZ1005: строка превышает 8192 байта.");
        const auto [it, inserted] = strings.try_emplace(token.text,
            static_cast<std::uint32_t>(module.constants.size()));
        if (inserted) {
            if (module.constants.size() == 4096)
                throw Diagnostic(token.position, "GZ1005: слишком много констант.");
            module.constants.push_back(token.text);
        }
        return it->second;
    }
    Type term(const Term& value) {
        const auto& token = value.token;
        if (value.kind == TermKind::group) return expression(value.args[0]);
        if (value.kind == TermKind::compare) {
            for (const auto& operand : value.args) javaValue(expression(operand), token);
            module.version = 7;
            emit(Op::compare, token.text == "!=", token);
            return Type::boolean;
        }
        if (value.kind != TermKind::atom) {
            serverOnly(token);
            const auto size = value.args.size();
            if ((value.kind == TermKind::javaClass && size != 1)
                || (value.kind == TermKind::construct && size == 0)
                || ((value.kind == TermKind::proxy || value.kind == TermKind::cast) && size != 2))
                throw Diagnostic(token.position, "GZ1002: неверное количество аргументов «" + token.text + "».");
            for (const auto& arg : value.args) javaValue(expression(arg), arg.terms.front().token);
            switch (value.kind) {
                case TermKind::javaClass: emit(Op::javaClass, 0, token); break;
                case TermKind::construct: emit(Op::javaNew, static_cast<std::uint32_t>(size - 1), token); break;
                case TermKind::proxy: emit(Op::javaProxy, 0, token); break;
                case TermKind::cast: emit(Op::javaCast, 0, token); break;
                case TermKind::method:
                    emit(Op::javaCall, (intern(token) << 8) | static_cast<std::uint32_t>(size - 1), token);
                    break;
                case TermKind::field: emit(Op::javaField, intern(token), token); break;
                case TermKind::index: emit(Op::javaIndex, 0, token); break;
                case TermKind::atom: case TermKind::group: case TermKind::compare: break;
            }
            return Type::java;
        }
        switch (token.kind) {
        case TokenKind::input: emit(Op::input, 0, token); return Type::string;
        case TokenKind::argumentCount: emit(Op::argumentCount, 0, token); return Type::integer;
        case TokenKind::argument: {
            std::uint32_t index = 0;
            auto result = std::from_chars(token.text.data(), token.text.data() + token.text.size(), index);
            if (result.ec != std::errc{} || index == 0 || index > 65535)
                throw Diagnostic(token.position, "GZ1002: номер аргумента должен быть от 1 до 65535.");
            emit(Op::argument, index, token);
            return Type::string;
        }
        default: break;
        }
        if (token.kind == TokenKind::requestBody) {
            if (handler.kind != HandlerKind::request)
                throw Diagnostic(token.position, "GZ1003: «тело запроса» доступно только внутри HTTP-маршрута.");
            emit(Op::requestBody, 0, token);
            return Type::string;
        }
        if (token.kind == TokenKind::string) {
            emit(Op::string, intern(token), token);
            return Type::string;
        }
        if (token.kind == TokenKind::number) {
            std::int32_t number{};
            const auto result = std::from_chars(token.text.data(), token.text.data() + token.text.size(), number);
            if (result.ec != std::errc{})
                throw Diagnostic(token.position, "GZ1004: число вне диапазона типа «целое».");
            emit(Op::integer, std::bit_cast<std::uint32_t>(number), token);
            return Type::integer;
        }
        if (token.kind == TokenKind::decimal) {
            serverOnly(token);
            const auto number = token.text;
            double result{};
            if (number.size() > 350 || std::from_chars(number.data(), number.data() + number.size(), result).ec != std::errc{} || !std::isfinite(result))
                throw Diagnostic(token.position, "GZ1004: число вне диапазона Java double.");
            emit(Op::javaDecimal, intern(token), token);
            return Type::java;
        }
        if (token.text == "истина" || token.text == "ложь" || (english && (token.text == "true" || token.text == "false"))) {
            emit(Op::boolean, token.text == "истина" || token.text == "true", token);
            return Type::boolean;
        }
        if (token.kind == TokenKind::punctuation) {
            emit(Op::player, 0, token);
            return Type::player;
        }
        if (plugin && !locals.contains(token.text)) {
            if (const auto parameter = parameters.find(token.text); parameter != parameters.end()) {
                serverOnly(token);
                emit(Op::javaContext, 4, token);
                emit(Op::integer, parameter->second, token);
                emit(Op::javaIndex, 0, token);
                return Type::java;
            }
            const auto index = context(token.text);
            if (index >= 0 || token.text == "ничего" || (english && token.text == "null")) {
                serverOnly(token);
                if (index >= 7) module.version = std::max<std::uint16_t>(module.version, 6);
                if (index >= 0) emit(Op::javaContext, static_cast<std::uint32_t>(index), token);
                else emit(Op::javaNull, 0, token);
                return Type::java;
            }
        }
        return load(token);
    }
    Type expression(const Expression& expression) {
        auto type = term(expression.terms.front());
        for (std::size_t i = 1; i < expression.terms.size(); ++i) {
            const auto& value = expression.terms[i];
            const auto& token = value.token;
            const auto right = term(value);
            if (type == Type::java || right == Type::java) {
                javaValue(type, token);
                javaValue(right, token);
                module.version = std::max<std::uint16_t>(module.version, 6);
                type = Type::java;
            } else if (type != Type::integer && type != Type::string)
                throw Diagnostic(token.position, "GZ1004: «плюс» применяется к двум строкам или двум целым.");
            else requireType(type, right, token);
            emit(Op::add, 0, token);
        }
        return type;
    }
};
}

Module compile(const Class& source) {
    const std::set<std::string> available{
        "газан.основа", "майнкрафт.Плагин", "майнкрафт.Игрок", "майнкрафт.события.ВходИгрока",
        "gazan.core", "minecraft.Plugin", "minecraft.Player"
    };
    std::set<std::string> imports;
    for (const auto& name : source.imports) {
        if (!available.contains(name) || !imports.insert(name).second)
            throw Diagnostic(source.name.position, "GZ1003: неизвестный или повторный импорт «" + name + "».");
    }
    if (source.handlers.size() > 128 || source.name.text.size() > 8192 || source.package.size() > 8192)
        throw Diagnostic(source.name.position, "GZ1005: превышено ограничение формата.");
    Module module{source.name.text, source.package, source.imports, {}, {},
        static_cast<std::uint16_t>(source.pluginVersion.empty() ? 1 : 6), source.pluginVersion};
    StringPool strings;
    std::set<std::pair<HandlerKind, std::string>> handlers;
    const auto hasWeb = std::any_of(source.handlers.begin(), source.handlers.end(),
        [](const Handler& handler) { return handler.kind == HandlerKind::request; });
    for (const auto& handler : source.handlers) {
        if (handler.kind == HandlerKind::main) {
            if (source.plugin || hasWeb)
                throw Diagnostic(handler.name.position, "GZ1003: «при запуске» требует отдельного консольного класса.");
            module.version = std::max<std::uint16_t>(module.version, 4);
        }
        if (handler.kind == HandlerKind::request) {
            if (source.plugin)
                throw Diagnostic(handler.name.position, "GZ1003: HTTP-маршрут доступен в обычном классе Gazan.");
            if (!validRoute(handler.name.text))
                throw Diagnostic(handler.name.position, "GZ1002: укажите «GET /путь» или «POST /путь» с ASCII-путём.");
            module.version = std::max<std::uint16_t>(module.version, 3);
        }
        if (!source.plugin && (handler.kind == HandlerKind::command || handler.kind == HandlerKind::join
                               || handler.kind == HandlerKind::event || handler.kind == HandlerKind::callback))
            throw Diagnostic(handler.name.position, "GZ1003: команда или событие требует «наследует Плагин».");
        if (handler.kind == HandlerKind::command &&
            !validCommand(handler.name.text, handler.permission))
            throw Diagnostic(handler.name.position, "GZ1002: неверное имя команды или разрешения.");
        if (handler.kind == HandlerKind::event || handler.kind == HandlerKind::callback) {
            module.version = std::max<std::uint16_t>(module.version, 5);
            if (handler.kind == HandlerKind::event &&
                (!validJavaName(handler.name.text) || !validEventOptions(handler.permission)))
                throw Diagnostic(handler.name.position, "GZ1002: неверное имя класса события или приоритет.");
            if (handler.kind == HandlerKind::callback && !validCallback(handler.name.text))
                throw Diagnostic(handler.name.position, "GZ1002: неверное имя обработчика Java.");
        }
        if (!handlers.emplace(handler.kind, handler.name.text).second)
            throw Diagnostic(handler.name.position, "GZ1003: повторный обработчик.");
        module.methods.push_back(Emitter(module, strings, handler, source.plugin, handler.english).run());
    }
    return module;
}
}
