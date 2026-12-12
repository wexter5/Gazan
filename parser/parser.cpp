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
        english = current().text == "package" || current().text == "import"
            || current().text == "public" || current().text == "class";
        if (english) return englishClass();
        if (match("пакет")) { result.package = qualified(); line(); }
        while (match("подключить")) {
            if (match("класс")) result.classes.push_back({identifier(), false});
            else if (match("библиотеку")) result.classes.push_back({identifier(), true});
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
    bool english = false;

    void terminator() {
        if (!match(";") && current().kind != TokenKind::newline && current().text != "}")
            fail("';' or a newline");
        blanks();
    }

    Class englishClass() {
        Class result;
        if (match("package")) { result.package = qualified(); terminator(); }
        while (match("import")) {
            if (match("class")) result.classes.push_back({identifier(), false});
            else if (match("library")) result.classes.push_back({identifier(), true});
            else result.imports.push_back(qualified());
            terminator();
        }
        match("public");
        expect("class");
        result.name = identifier();
        if (match("extends")) { expect("Plugin"); result.plugin = true; }
        expect("{");
        blanks();
        if (match("version")) {
            const auto version = require(TokenKind::string, "a quoted plugin version");
            if (!result.plugin || version.text.empty() || version.text.size() > 64 ||
                version.text.find_first_of("\n\t") != std::string::npos)
                throw Diagnostic(version.position, "GZ1002: invalid plugin version.");
            result.pluginVersion = version.text;
            terminator();
        }
        while (!match("}")) {
            result.handlers.push_back(englishHandler());
            blanks();
        }
        blanks();
        require(TokenKind::end, "end of file");
        return result;
    }

    Handler englishHandler() {
        Handler result{};
        result.english = true;
        result.name = current();
        if (match("command")) {
            result.kind = HandlerKind::command;
            result.name = require(TokenKind::string, "a quoted command name");
            if (match("permission")) result.permission = require(TokenKind::string, "a quoted permission").text;
        } else if (match("method")) {
            result.kind = HandlerKind::callback;
            result.name = identifier();
            expect("(");
            if (!match(")")) {
                do {
                    if (result.parameters.size() == 32) fail("at most 32 parameters");
                    result.parameters.push_back(identifier());
                } while (match(","));
                expect(")");
            }
        } else if (match("route")) {
            result.kind = HandlerKind::request;
            result.name = require(TokenKind::string, "a route such as \"GET /\"");
        } else {
            result.name.text.clear();
            expect("on");
            if (match("enable")) result.kind = HandlerKind::enable;
            else if (match("disable")) result.kind = HandlerKind::disable;
            else if (match("start")) result.kind = HandlerKind::main;
            else {
                expect("event");
                result.kind = HandlerKind::event;
                result.name = require(current().kind == TokenKind::string ? TokenKind::string : TokenKind::word,
                    "an event name or a quoted Java class");
                if (result.name.text == "PlayerJoin") result.name.text = "org.bukkit.event.player.PlayerJoinEvent";
                else if (result.name.text == "PlayerQuit") result.name.text = "org.bukkit.event.player.PlayerQuitEvent";
                else if (result.name.text == "BlockBreak") result.name.text = "org.bukkit.event.block.BlockBreakEvent";
                else if (result.name.text == "BlockPlace") result.name.text = "org.bukkit.event.block.BlockPlaceEvent";
                expect("as");
                result.eventVariable = identifier().text;
                result.permission = match("priority") ? identifier().text : "NORMAL";
                result.permission += match("ignoreCancelled") ? ":1" : ":0";
            }
        }
        result.statements = englishBlock(result, 0);
        return result;
    }

    std::vector<Statement> englishBlock(const Handler& handler, unsigned depth) {
        blanks();
        expect("{");
        blanks();
        std::vector<Statement> result;
        while (!match("}")) {
            result.push_back(englishStatement(handler, depth));
            blanks();
        }
        return result;
    }

    Statement englishStatement(const Handler& handler, unsigned depth) {
        Statement result{StatementKind::evaluate, current(), Type::infer, {}, 0, {}, {}};
        if (match("while") || match("repeat")) {
            if (depth == 32) fail("at most 32 nested blocks");
            result.kind = result.name.text == "while" ? StatementKind::whileLoop : StatementKind::repeat;
            expect("(");
            result.expression = expression(handler);
            expect(")");
            result.yes = englishBlock(handler, depth + 1);
            return result;
        }
        if (match("if")) {
            if (depth == 32) fail("at most 32 nested blocks");
            result.kind = StatementKind::condition;
            expect("(");
            result.expression = expression(handler);
            expect(")");
            result.yes = englishBlock(handler, depth + 1);
            blanks();
            if (match("else")) result.no = englishBlock(handler, depth + 1);
            return result;
        }
        const auto keyword = current().text;
        if (match("let") || match("string") || match("int") || match("bool")) {
            result.kind = StatementKind::define;
            if (keyword == "string") result.type = Type::string;
            if (keyword == "int") result.type = Type::integer;
            if (keyword == "bool") result.type = Type::boolean;
            result.name = identifier();
            expect("=");
        } else if (current().kind == TokenKind::word && cursor + 1 < tokens.size()
            && tokens[cursor + 1].kind == TokenKind::punctuation && tokens[cursor + 1].text == "=") {
            result.kind = StatementKind::assign;
            result.name = identifier();
            expect("=");
        } else if (match("return")) result.kind = StatementKind::result;
        else if (match("log")) result.kind = StatementKind::log;
        else if (match("print")) result.kind = StatementKind::print;
        else if (match("exit")) result.kind = StatementKind::exit;
        else if (match("spawn")) {
            result.kind = StatementKind::spawn;
            expect("(");
            expect(")");
            terminator();
            return result;
        } else if (match("randomTeleport")) result.kind = StatementKind::randomTeleport;
        else if (match("reply")) {
            result.kind = StatementKind::reply;
            const auto code = require(TokenKind::number, "an HTTP status code");
            unsigned status = 0;
            if (std::from_chars(code.text.data(), code.text.data() + code.text.size(), status).ec != std::errc{}
                || status < 200 || status > 599)
                throw Diagnostic(code.position, "GZ1002: HTTP status must be between 200 and 599.");
            unsigned media = 0;
            if (match("html")) media = 1;
            else if (match("json")) media = 2;
            else expect("text");
            result.operand = (status << 8) | media;
        } else if (match("ask")) {
            result.kind = StatementKind::modelReply;
            result.name = require(TokenKind::string, "a quoted model name");
            expect(",");
        }
        result.expression = expression(handler);
        terminator();
        return result;
    }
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
        {"получить", "идентификатор", "getUniqueId", 0},
        {"проверить", "разрешение", "hasPermission", 1},
        {"выполнить", "запрос", "execute", 1},
        {"выбрать", "запись", "first", 1},
        {"содержит", "значение", "contains", 1},
        {"заменить", "совпадения", "replaceMatches", 1},
        {"соединить", "строки", "joinText", 1},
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
        static constexpr std::string_view englishReserved[] = {"class", "extends", "public", "on", "command", "route",
            "method", "if", "else", "let", "string", "int", "bool", "true", "false", "null", "return",
            "import", "package", "version", "this", "server", "sender", "args", "state", "plugin", "services"};
        static constexpr std::array<std::string_view, 34> reserved{
            "пакет", "подключить", "открытый", "класс", "наследует", "конец", "класса",
            "при", "включении", "выключении", "событии", "как", "команда", "команды",
            "разрешение", "пусть", "строка", "целое", "логическое", "Игрок", "истина",
            "ложь", "плюс", "вывести", "журнал", "отправитель", "отправить", "сообщение",
            "получить", "игрока", "Плагин", "ВходИгрока", "если", "иначе"
        };
        // Contextual words such as «сообщение» and type names are usable in names.
        if (current().kind == TokenKind::word) {
            if (english && std::find(std::begin(englishReserved), std::end(englishReserved), current().text)
                != std::end(englishReserved)) fail("an identifier");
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
                        else if (name == "ПодключениеИгрока") result.name.text = "org.bukkit.event.player.PlayerJoinEvent";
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
        const bool groupedTerm = english && match("(");
        Term value;
        if (groupedTerm) {
            auto grouped = expression(handler, depth + 1);
            expect(")");
            value = {grouped.terms.front().token, TermKind::group, {std::move(grouped)}};
        } else {
            value = {atom(handler), TermKind::atom, {}};
        }
        const auto origin = value.token;
        if (english && !groupedTerm && origin.kind == TokenKind::word && match("(")) {
            auto args = arguments(handler, depth);
            if (origin.text == "javaClass") value = {origin, TermKind::javaClass, std::move(args)};
            else if (origin.text == "newJava") value = {origin, TermKind::construct, std::move(args)};
            else if (origin.text == "javaProxy") value = {origin, TermKind::proxy, std::move(args)};
            else if (origin.text == "javaCast") value = {origin, TermKind::cast, std::move(args)};
            else if (std::any_of(botFunctions.begin(), botFunctions.end(),
                [&](const BotFunction& function) { return function.name == origin.text; }))
                value = {origin, TermKind::botCall, std::move(args)};
            else if (handler.kind == HandlerKind::main && origin.text == "arg" && args.size() == 1
                && args[0].terms.size() == 1 && args[0].terms[0].kind == TermKind::atom
                && args[0].terms[0].token.kind == TokenKind::number) {
                value.token = args[0].terms[0].token;
                value.token.kind = TokenKind::argument;
            } else if (handler.kind == HandlerKind::main && args.empty() && origin.text == "readLine")
                value.token.kind = TokenKind::input;
            else if (handler.kind == HandlerKind::main && args.empty() && origin.text == "argCount")
                value.token.kind = TokenKind::argumentCount;
            else {
                static constexpr std::string_view builtins[] = {"newObject", "openDatabase", "findResource",
                    "publishResource", "declareOperatorPermission", "isPlayer", "list", "schedule", "text",
                    "hundredths", "joinText", "replaceMatches", "material", "item", "countArguments"};
                if (std::find(std::begin(builtins), std::end(builtins), origin.text) == std::end(builtins))
                    throw Diagnostic(origin.position, "GZ1002: unknown function '" + origin.text + "'.");
                value = builtin(origin, origin.text, std::move(args));
            }
        } else if (english && !groupedTerm && origin.kind == TokenKind::word && origin.text == "requestBody") {
            value.token.kind = TokenKind::requestBody;
        } else if (!english && origin.kind == TokenKind::word) {
            if (origin.text == "число" && match("аргументов"))
                value = builtin(origin, "countArguments", {Expression{{Term{{TokenKind::word, "аргументы", origin.position}, TermKind::atom, {}}}}});
            else if (origin.text == "аргумент" && current().kind == TokenKind::number)
                value = builtin(origin, "argument", {Expression{{Term{{TokenKind::word, "аргументы", origin.position}, TermKind::atom, {}}}},
                    Expression{{Term{tokens[cursor++], TermKind::atom, {}}}}});
            else if (origin.text == "создать" && match("объект"))
                value = builtin(origin, "newObject", {Expression{{literal(origin, identifier().text)}}});
            else if (origin.text == "открыть" && match("базу"))
                value = builtin(origin, "openDatabase", {Expression{{term(handler, depth + 1)}}});
            else if (origin.text == "найти" && match("ресурс"))
                value = builtin(origin, "findResource", {Expression{{term(handler, depth + 1)}}});
            else if (origin.text == "доли" && match("из"))
                value = builtin(origin, "hundredths", {Expression{{term(handler, depth + 1)}}});
            else if (origin.text == "проверить" && match("игрока"))
                value = builtin(origin, "isPlayer", {Expression{{term(handler, depth + 1)}}});
            else if (origin.text == "размер" && match("списка"))
                value = builtin(origin, "countArguments", {Expression{{term(handler, depth + 1)}}});
            else if (origin.text == "список" && match("из")) {
                expect("(");
                value = builtin(origin, "list", arguments(handler, depth));
            }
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
            } else if (const auto* action = english ? nullptr : phrase()) {
                cursor += 2;
                std::vector<Expression> args;
                for (unsigned i = 0; i < action->args; ++i) {
                    if (i > 0) expect("значение");
                    if (action->method == "invoke") args.push_back(Expression{{literal(origin, identifier().text)}});
                    else args.push_back(Expression{{term(handler, chain + 1)}});
                }
                if ((action->method == "invoke" || action->method == "execute" || action->method == "first"
                    || action->method == "replaceMatches" || action->method == "joinText") && match("с")) {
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
        if (english && current().kind == TokenKind::punctuation
            && std::find(comparisons.begin(), comparisons.end(), current().text) != comparisons.end()) {
            const auto op = tokens[cursor++];
            Expression right;
            do { right.terms.push_back(term(handler, depth)); } while (match("+"));
            return Expression{{Term{op, TermKind::compare, {std::move(result), std::move(right)}}}};
        }
        if (!english && match("равно")) {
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
        } else if (match("опубликовать")) {
            expect("ресурс");
            auto name = expression(handler);
            expect("значение");
            auto value = expression(handler);
            result.kind = StatementKind::evaluate;
            result.expression.terms.push_back(builtin(result.name, "publishResource", {std::move(name), std::move(value)}));
            line();
            return result;
        } else if (match("объявить")) {
            expect("разрешение");
            auto name = expression(handler);
            expect("для");
            expect("операторов");
            result.kind = StatementKind::evaluate;
            result.expression.terms.push_back(builtin(result.name, "declareOperatorPermission", {std::move(name)}));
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
