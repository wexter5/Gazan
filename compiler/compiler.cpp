#include "compiler/gazan.hpp"

#include <algorithm>
#include <bit>
#include <charconv>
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
        default: return "пусть";
    }
}

class Emitter {
public:
    Emitter(Module& module, StringPool& strings, const Handler& handler)
        : module(module), strings(strings), handler(handler), method{handler.kind, handler.name.text, handler.permission, 0, {}} {}

    Method run() {
        bool hasTeleport = false;
        bool hasReply = false;
        bool exited = false;
        for (const auto& statement : handler.statements) {
            if (exited) throw Diagnostic(statement.name.position, "GZ1003: после завершения программы есть инструкции.");
            if (statement.kind == StatementKind::spawn || statement.kind == StatementKind::randomTeleport) {
                if (handler.kind != HandlerKind::command || hasTeleport)
                    throw Diagnostic(statement.name.position, "GZ1003: телепортация допускается один раз в команде.");
                if (statement.kind == StatementKind::randomTeleport) {
                    requireType(Type::integer, expression(statement.expression), statement.expression.terms.front());
                    emit(Op::randomTeleport, 0, statement.name);
                } else {
                    emit(Op::spawn, 0, statement.name);
                }
                hasTeleport = true;
                if (module.version < 2) module.version = 2;
                continue;
            }
            const auto& first = statement.expression.terms.front();
            if (statement.kind == StatementKind::send) {
                if (statement.name.text == "отправитель" && handler.kind == HandlerKind::command)
                    emit(Op::player, 0, statement.name);
                else
                    requireType(Type::player, load(statement.name), statement.name);
            }
            const auto type = expression(statement.expression);
            if (statement.kind == StatementKind::define) {
                if (statement.type != Type::infer) requireType(statement.type, type, first);
                if (statement.name.text == "отправитель" || statement.name.text == "журнал"
                    || statement.name.text == handler.eventVariable || locals.contains(statement.name.text))
                    throw Diagnostic(statement.name.position, "GZ1003: имя уже занято.");
                if (locals.size() == 512)
                    throw Diagnostic(statement.name.position, "GZ1005: слишком много переменных.");
                const auto slot = static_cast<std::uint32_t>(locals.size());
                locals.emplace(statement.name.text, Local{type, slot});
                emit(Op::store, slot, statement.name);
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
                requireType(Type::string, type, first);
                emit(statement.kind == StatementKind::log ? Op::log : Op::send, 0, first);
            }
        }
        if (handler.kind == HandlerKind::request && !hasReply)
            throw Diagnostic(handler.name.position, "GZ1003: HTTP-маршрут должен отправить ответ.");
        method.localCount = static_cast<std::uint16_t>(locals.size());
        emit(Op::halt, 0, handler.name);
        foldConstants(method.code);
        return std::move(method);
    }

private:
    Module& module;
    StringPool& strings;
    const Handler& handler;
    Method method;
    std::unordered_map<std::string, Local> locals;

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
    Type term(const Token& token) {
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
        if (token.text == "истина" || token.text == "ложь") {
            emit(Op::boolean, token.text == "истина", token);
            return Type::boolean;
        }
        if (token.kind == TokenKind::punctuation) {
            emit(Op::player, 0, token);
            return Type::player;
        }
        return load(token);
    }
    Type expression(const Expression& expression) {
        const auto type = term(expression.terms.front());
        for (std::size_t i = 1; i < expression.terms.size(); ++i) {
            const auto& token = expression.terms[i];
            if (type != Type::integer && type != Type::string)
                throw Diagnostic(token.position, "GZ1004: «плюс» применяется к двум строкам или двум целым.");
            requireType(type, term(token), token);
            emit(Op::add, 0, token);
        }
        return type;
    }
};
}

Module compile(const Class& source) {
    const std::set<std::string> available{
        "газан.основа", "майнкрафт.Плагин", "майнкрафт.Игрок", "майнкрафт.события.ВходИгрока"
    };
    std::set<std::string> imports;
    for (const auto& name : source.imports) {
        if (!available.contains(name) || !imports.insert(name).second)
            throw Diagnostic(source.name.position, "GZ1003: неизвестный или повторный импорт «" + name + "».");
    }
    if (source.handlers.size() > 128 || source.name.text.size() > 8192 || source.package.size() > 8192)
        throw Diagnostic(source.name.position, "GZ1005: превышено ограничение формата.");
    Module module{source.name.text, source.package, source.imports, {}, {}};
    StringPool strings;
    std::set<std::pair<HandlerKind, std::string>> handlers;
    const auto hasWeb = std::any_of(source.handlers.begin(), source.handlers.end(),
        [](const Handler& handler) { return handler.kind == HandlerKind::request; });
    for (const auto& handler : source.handlers) {
        if (handler.kind == HandlerKind::main) {
            if (source.plugin || hasWeb)
                throw Diagnostic(handler.name.position, "GZ1003: «при запуске» требует отдельного консольного класса.");
            module.version = 4;
        }
        if (handler.kind == HandlerKind::request) {
            if (source.plugin)
                throw Diagnostic(handler.name.position, "GZ1003: HTTP-маршрут доступен в обычном классе Gazan.");
            if (!validRoute(handler.name.text))
                throw Diagnostic(handler.name.position, "GZ1002: укажите «GET /путь» или «POST /путь» с ASCII-путём.");
            module.version = 3;
        }
        if (!source.plugin && (handler.kind == HandlerKind::command || handler.kind == HandlerKind::join))
            throw Diagnostic(handler.name.position, "GZ1003: команда или событие требует «наследует Плагин».");
        if (handler.kind == HandlerKind::command &&
            !validCommand(handler.name.text, handler.permission))
            throw Diagnostic(handler.name.position, "GZ1002: неверное имя команды или разрешения.");
        if (!handlers.emplace(handler.kind, handler.name.text).second)
            throw Diagnostic(handler.name.position, "GZ1003: повторный обработчик.");
        module.methods.push_back(Emitter(module, strings, handler).run());
    }
    return module;
}
}
