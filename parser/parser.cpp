#include "compiler/gazan.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <utility>

namespace gazan {
namespace {
class Parser {
public:
    explicit Parser(std::vector<Token> tokens) : tokens(std::move(tokens)) {}

    Class run() {
        Class result;
        blanks();
        if (match("пакет")) { result.package = qualified(); line(); }
        while (match("подключить")) {
            if (match("класс")) result.classes.push_back(identifier());
            else result.imports.push_back(qualified());
            line();
        }
        match("открытый");
        expect("класс");
        result.name = identifier();
        if (match("наследует")) { expect("Плагин"); result.plugin = true; }
        expect(":");
        line();
        if (match("версия")) {
            result.pluginVersion = require(TokenKind::string, "версия плагина в кавычках").text;
            if (!result.plugin || result.pluginVersion.empty() || result.pluginVersion.size() > 64
                || result.pluginVersion.find_first_of("\n\t") != std::string::npos)
                fail("версия плагина длиной от 1 до 64 байт");
            line();
        }
        while (!match("конец")) result.handlers.push_back(handler());
        expect("класса");
        line();
        require(TokenKind::end, "конец файла");
        return result;
    }

private:
    std::vector<Token> tokens;
    std::size_t cursor = 0;
    struct ServerPhrase { std::string_view verb, noun, method; unsigned args; };
    static constexpr ServerPhrase phrases[] = {
        {"получить", "игрока", "getPlayer", 0}, {"получить", "мир", "getWorld", 1},
        {"получить", "миры", "getWorlds", 0}, {"получить", "игроков", "getOnlinePlayers", 0},
        {"получить", "инвентарь", "getInventory", 0}, {"получить", "имя", "getName", 0},
        {"получить", "блок", "getBlock", 0}, {"получить", "материал", "getType", 0},
        {"получить", "размер", "size", 0}, {"установить", "время", "setTime", 1},
        {"установить", "здоровье", "setHealth", 1}, {"разослать", "сообщение", "broadcastMessage", 1},
        {"отправить", "сообщение", "sendMessage", 1}, {"отменить", "событие", "setCancelled", 0},
        {"получить", "свойство", "get", 1}, {"записать", "свойство", "put", 2},
        {"увеличить", "свойство", "increment", 1},
        {"вызвать", "метод", "invoke", 1}, {"выдать", "предмет", "addItem", 1},
    };

    Term literal(const Token& origin, std::string value) {
        return Term{{TokenKind::string, std::move(value), origin.position}, TermKind::atom, {}};
    }

    Term call(const Token& origin, std::string_view name, Term receiver, std::vector<Expression> args = {}) {
        args.insert(args.begin(), Expression{{std::move(receiver)}});
        return {{TokenKind::word, std::string(name), origin.position}, TermKind::method, std::move(args)};
    }

    Term builtin(const Token& origin, std::string_view name, std::vector<Expression> args = {}) {
        return call(origin, name, Term{{TokenKind::word, "службы", origin.position}, TermKind::atom, {}}, std::move(args));
    }

    const ServerPhrase* phrase(std::size_t offset = 0) const {
        if (cursor + offset + 1 >= tokens.size()) return nullptr;
        const auto& verb = tokens[cursor + offset];
        const auto& noun = tokens[cursor + offset + 1];
        if (verb.kind != TokenKind::word || noun.kind != TokenKind::word) return nullptr;
        for (const auto& entry : phrases)
            if (verb.text == entry.verb && noun.text == entry.noun) return &entry;
        return nullptr;
    }

    const Token& current() const { return tokens[cursor]; }
    [[noreturn]] void fail(const std::string& expected) const {
        throw Diagnostic(current().position, "GZ1002: ожидалось " + expected + ".");
    }
    bool match(std::string_view value) {
        if ((current().kind != TokenKind::word && current().kind != TokenKind::punctuation)
            || current().text != value) return false;
        ++cursor;
        return true;
    }
    void expect(std::string_view value) {
        if (!match(value)) fail("«" + std::string(value) + "»");
    }
    Token require(TokenKind kind, const std::string& expected) {
        if (current().kind != kind) fail(expected);
        return tokens[cursor++];
    }
    Token identifier() {
        static constexpr std::array<std::string_view, 34> reserved{
            "пакет", "подключить", "открытый", "класс", "наследует", "конец", "класса",
            "при", "включении", "выключении", "событии", "как", "команда", "команды",
            "разрешение", "пусть", "строка", "целое", "логическое", "Игрок", "истина",
            "ложь", "плюс", "вывести", "журнал", "отправитель", "отправить", "сообщение",
            "получить", "игрока", "Плагин", "ВходИгрока", "если", "иначе"
        };
        // Contextual words such as «сообщение» and type names are usable in names.
        if (current().kind == TokenKind::word) {
            const auto it = std::find(reserved.begin(), reserved.end(), current().text);
            if (it == reserved.end() || (it >= reserved.begin() + 16 && it < reserved.begin() + 20)
                || (it >= reserved.begin() + 23 && it < reserved.begin() + 32))
                return tokens[cursor++];
        }
        fail("имя");
    }
    std::string qualified() {
        auto name = identifier().text;
        while (match(".")) name += "." + identifier().text;
        return name;
    }
    void blanks() { while (current().kind == TokenKind::newline) ++cursor; }
    void line() {
        if (current().kind != TokenKind::newline && current().kind != TokenKind::end)
            fail("окончание строки");
        blanks();
    }
    Handler handler() {
        Handler result{};
        if (match("команда")) {
            result.kind = HandlerKind::command;
            result.name = require(TokenKind::string, "имя команды в кавычках");
            if (match("разрешение"))
                result.permission = require(TokenKind::string, "разрешение в кавычках").text;
        } else if (match("метод")) {
            result.kind = HandlerKind::callback;
            result.name = identifier();
        } else {
            result.name = current();
            expect("при");
            if (match("включении")) result.kind = HandlerKind::enable;
            else if (match("выключении")) result.kind = HandlerKind::disable;
            else if (match("запуске")) result.kind = HandlerKind::main;
            else if (match("запросе")) {
                result.kind = HandlerKind::request;
                result.name = require(TokenKind::string, "HTTP-маршрут вида «GET /путь»");
            } else if (match("вызове")) {
                result.kind = HandlerKind::callback;
                result.name = require(TokenKind::string, "имя обработчика Java");
            } else {
                expect("событии");
                if (match("ВходИгрока")) result.kind = HandlerKind::join;
                else {
                    result.kind = HandlerKind::event;
                    if (current().kind == TokenKind::string) result.name = tokens[cursor++];
                    else {
                        result.name = require(TokenKind::word, "имя события");
                        const auto& name = result.name.text;
                        if (name == "ВходИгрока") result.name.text = "org.bukkit.event.player.PlayerJoinEvent";
                        else if (name == "ВыходИгрока") result.name.text = "org.bukkit.event.player.PlayerQuitEvent";
                        else if (name == "РазрушениеБлока") result.name.text = "org.bukkit.event.block.BlockBreakEvent";
                        else if (name == "УстановкаБлока") result.name.text = "org.bukkit.event.block.BlockPlaceEvent";
                        else throw Diagnostic(result.name.position, "GZ1002: неизвестное имя события.");
                    }
                }
                expect("как");
                result.eventVariable = identifier().text;
                if (result.kind == HandlerKind::event) {
                    result.permission = match("приоритет") ? identifier().text : "NORMAL";
                    static constexpr std::pair<std::string_view, std::string_view> priorities[] = {
                        {"низший", "LOWEST"}, {"низкий", "LOW"}, {"обычный", "NORMAL"},
                        {"высокий", "HIGH"}, {"высший", "HIGHEST"}, {"наблюдение", "MONITOR"}
                    };
                    for (const auto& [russian, api] : priorities) {
                        if (result.permission == russian) { result.permission = api; break; }
                    }
                    result.permission += match("пропускатьОтменённые") ? ":1" : ":0";
                }
            }
            if (result.kind != HandlerKind::request && result.kind != HandlerKind::event
                && result.kind != HandlerKind::callback) result.name.text.clear();
        }
        expect(":");
        line();
        while (!match("конец")) result.statements.push_back(statement(result));
        if (result.kind == HandlerKind::command) expect("команды");
        line();
        return result;
    }
    Token atom(const Handler& handler) {
        if (match("-")) {
            auto value = require(current().kind == TokenKind::decimal ? TokenKind::decimal : TokenKind::number, "число");
            value.text.insert(0, "-");
            return value;
        }
        const auto token = current();
        if (token.kind == TokenKind::string || token.kind == TokenKind::number || token.kind == TokenKind::decimal
            || token.kind == TokenKind::word) {
            ++cursor;
            if (token.kind == TokenKind::word && token.text == "тело" && match("запроса"))
                return {TokenKind::requestBody, {}, token.position};
            if (handler.kind == HandlerKind::main && token.kind == TokenKind::word) {
                if (token.text == "читать" && match("строку"))
                    return {TokenKind::input, {}, token.position};
                if (token.text == "число" && match("аргументов"))
                    return {TokenKind::argumentCount, {}, token.position};
                if (token.text == "аргумент" && current().kind == TokenKind::number) {
                    auto index = require(TokenKind::number, "номер аргумента");
                    index.kind = TokenKind::argument;
                    return index;
                }
            }
            if (handler.kind == HandlerKind::join && token.kind == TokenKind::word
                && token.text == handler.eventVariable && match("получить")) {
                expect("игрока");
                return {TokenKind::punctuation, "игрок", token.position};
            }
            return token;
        }
        fail("выражение");
    }
    std::vector<Expression> arguments(const Handler& handler, unsigned depth) {
        std::vector<Expression> args;
        if (!match(")")) {
            do {
                if (args.size() == 32) fail("не более 32 аргументов");
                args.push_back(expression(handler, depth + 1));
            } while (match(","));
            expect(")");
        }
        return args;
    }
    Term term(const Handler& handler, unsigned depth) {
        if (depth > 48) fail("не более 48 вложенных выражений");
        Term value{atom(handler), TermKind::atom, {}};
        const auto origin = value.token;
        if (origin.kind == TokenKind::word) {
            if (origin.text == "число" && match("аргументов"))
                value = builtin(origin, "countArguments", {Expression{{Term{{TokenKind::word, "аргументы", origin.position}, TermKind::atom, {}}}}});
            else if (origin.text == "аргумент" && current().kind == TokenKind::number)
                value = builtin(origin, "argument", {Expression{{Term{{TokenKind::word, "аргументы", origin.position}, TermKind::atom, {}}}},
                    Expression{{Term{tokens[cursor++], TermKind::atom, {}}}}});
            else if (origin.text == "создать" && match("объект"))
                value = builtin(origin, "newObject", {Expression{{literal(origin, identifier().text)}}});
            else if (origin.text == "текст" && match("из"))
                value = builtin(origin, "text", {Expression{{term(handler, depth + 1)}}});
            else if (origin.text == "материал" && current().kind == TokenKind::word)
                value = builtin(origin, "material", {Expression{{literal(origin, identifier().text)}}});
            else if (origin.text == "создать" && match("предмет"))
                value = builtin(origin, "item", {Expression{{term(handler, depth + 1)}}});
        }
        if (value.token.kind == TokenKind::word && current().text == "(") {
            const auto& name = value.token.text;
            if (name == "классЯва") value.kind = TermKind::javaClass;
            else if (name == "создатьЯва") value.kind = TermKind::construct;
            else if (name == "обработчикЯва") value.kind = TermKind::proxy;
            else if (name == "типЯва") value.kind = TermKind::cast;
            if (value.kind != TermKind::atom) {
                expect("(");
                value.args = arguments(handler, depth);
            }
        }
        unsigned chain = depth;
        for (;;) {
            Term next{current(), TermKind::atom, {}};
            if (match(".")) {
                next.token = require(TokenKind::word, "имя метода или поля Java");
                next.kind = match("(") ? TermKind::method : TermKind::field;
                if (next.kind == TermKind::method) next.args = arguments(handler, chain);
            } else if (match("[")) {
                next.kind = TermKind::index;
                next.args.push_back(expression(handler, chain + 1));
                expect("]");
            } else if (const auto* action = phrase()) {
                cursor += 2;
                std::vector<Expression> args;
                for (unsigned i = 0; i < action->args; ++i) {
                    if (i > 0) expect("значение");
                    if (action->method == "invoke") args.push_back(Expression{{literal(origin, identifier().text)}});
                    else args.push_back(Expression{{term(handler, chain + 1)}});
                }
                if (action->method == "invoke" && match("с")) {
                    do {
                        if (args.size() == 32) fail("не более 31 аргумента метода");
                        args.push_back(Expression{{term(handler, chain + 1)}});
                    } while (match(","));
                }
                if (action->method == "setCancelled")
                    args.push_back(Expression{{Term{{TokenKind::word, "истина", origin.position}, TermKind::atom, {}}}});
                next = call(origin, action->method, std::move(value), std::move(args));
                value = std::move(next);
                if (++chain > 48) fail("не более 48 вложенных выражений");
                continue;
            } else break;
            if (++chain > 48) fail("не более 48 вложенных выражений");
            Expression receiver;
            receiver.terms.push_back(std::move(value));
            next.args.insert(next.args.begin(), std::move(receiver));
            value = std::move(next);
        }
        return value;
    }
    Expression expression(const Handler& handler, unsigned depth = 0) {
        if (depth > 48) fail("не более 48 вложенных выражений");
        Expression result;
        do { result.terms.push_back(term(handler, depth)); } while (match("плюс") || match("+"));
        if (match("равно")) {
            std::vector<Expression> args;
            args.push_back(std::move(result));
            args.push_back(expression(handler, depth + 1));
            const auto origin = args.front().terms.front().token;
            return Expression{{builtin(origin, "equal", std::move(args))}};
        }
        return result;
    }
    Statement statement(const Handler& handler, unsigned depth = 0) {
        Statement result{StatementKind::define, current(), Type::infer, {}, 0, {}, {}};
        if (match("если")) {
            if (depth == 32) fail("не более 32 вложенных условий");
            result.kind = StatementKind::condition;
            result.expression = expression(handler);
            expect(":");
            line();
            while (current().kind != TokenKind::word || (current().text != "конец" && current().text != "иначе"))
                result.yes.push_back(statement(handler, depth + 1));
            if (match("иначе")) {
                expect(":");
                line();
                while (current().kind != TokenKind::word || current().text != "конец")
                    result.no.push_back(statement(handler, depth + 1));
            }
            expect("конец");
            expect("если");
            line();
            return result;
        }
        if (current().kind == TokenKind::word && current().text == "отправитель"
            && tokens[cursor + 1].kind == TokenKind::word && tokens[cursor + 1].text == "телепортироваться") {
            result.name = identifier();
            expect("телепортироваться");
            if (match("на")) {
                expect("спавн");
                result.kind = StatementKind::spawn;
                line();
                return result;
            }
            expect("случайно");
            expect("в");
            expect("радиусе");
            result.kind = StatementKind::randomTeleport;
        } else if (current().kind == TokenKind::word && cursor + 2 < tokens.size()
            && tokens[cursor + 1].text == "отправить" && tokens[cursor + 2].text == "сообщение") {
            result.kind = StatementKind::send;
            result.name = identifier();
            expect("отправить");
            expect("сообщение");
        } else if (match("запланировать")) {
            auto name = identifier();
            expect("через");
            auto time = expression(handler);
            expect("тиков");
            result.kind = StatementKind::evaluate;
            result.expression.terms.push_back(builtin(result.name, "schedule",
                {Expression{{literal(name, name.text)}}, std::move(time)}));
            line();
            return result;
        } else if (current().kind == TokenKind::word && phrase(1)) {
            result.kind = StatementKind::evaluate;
        } else if (match("пусть")) result.name = identifier();
        else if (match("строка")) { result.type = Type::string; result.name = identifier(); }
        else if (match("целое")) { result.type = Type::integer; result.name = identifier(); }
        else if (match("логическое")) { result.type = Type::boolean; result.name = identifier(); }
        else if (match("Игрок")) { result.type = Type::player; result.name = identifier(); }
        else if (match("журнал")) { expect("вывести"); result.kind = StatementKind::log; }
        else if (match("вывести")) result.kind = StatementKind::log;
        else if (match("напечатать")) result.kind = StatementKind::print;
        else if (match("выполнить")) result.kind = StatementKind::evaluate;
        else if (match("вернуть")) result.kind = StatementKind::result;
        else if (match("завершить")) {
            result.kind = StatementKind::exit;
            expect("с");
            expect("кодом");
        }
        else if (match("спросить")) {
            result.kind = StatementKind::modelReply;
            expect("модель");
            result.name = require(TokenKind::string, "имя модели в кавычках");
            expect("с");
            expect("запросом");
        } else if (match("ответить")) {
            result.kind = StatementKind::reply;
            const auto code = require(TokenKind::number, "код HTTP-ответа");
            std::uint32_t status = 0;
            const auto parsed = std::from_chars(code.text.data(), code.text.data() + code.text.size(), status);
            if (parsed.ec != std::errc{} || status < 200 || status > 599)
                throw Diagnostic(code.position, "GZ1002: код ответа должен быть от 200 до 599.");
            std::uint32_t media = 0;
            if (match("html")) media = 1;
            else if (match("жсон")) media = 2;
            else expect("текст");
            result.operand = (status << 8) | media;
        }
        else fail("объявление или действие");
        if (result.kind == StatementKind::define) expect("=");
        result.expression = expression(handler);
        line();
        return result;
    }
};
}

Class parse(std::vector<Token> tokens) { return Parser(std::move(tokens)).run(); }
}
