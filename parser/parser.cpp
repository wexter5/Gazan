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
        while (match("подключить")) { result.imports.push_back(qualified()); line(); }
        match("открытый");
        expect("класс");
        result.name = identifier();
        if (match("наследует")) { expect("Плагин"); result.plugin = true; }
        expect(":");
        line();
        while (!match("конец")) result.handlers.push_back(handler());
        expect("класса");
        line();
        require(TokenKind::end, "конец файла");
        return result;
    }

private:
    std::vector<Token> tokens;
    std::size_t cursor = 0;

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
        } else {
            result.name = current();
            expect("при");
            if (match("включении")) result.kind = HandlerKind::enable;
            else if (match("выключении")) result.kind = HandlerKind::disable;
            else if (match("запуске")) result.kind = HandlerKind::main;
            else if (match("запросе")) {
                result.kind = HandlerKind::request;
                result.name = require(TokenKind::string, "HTTP-маршрут вида «GET /путь»");
            } else {
                expect("событии");
                expect("ВходИгрока");
                expect("как");
                result.kind = HandlerKind::join;
                result.eventVariable = identifier().text;
            }
            if (result.kind != HandlerKind::request) result.name.text.clear();
        }
        expect(":");
        line();
        while (!match("конец")) result.statements.push_back(statement(result));
        if (result.kind == HandlerKind::command) expect("команды");
        line();
        return result;
    }
    Token term(const Handler& handler) {
        if (match("-")) {
            auto value = require(TokenKind::number, "целое число");
            value.text.insert(0, "-");
            return value;
        }
        const auto token = current();
        if (token.kind == TokenKind::string || token.kind == TokenKind::number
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
            if (!handler.eventVariable.empty() && token.kind == TokenKind::word
                && token.text == handler.eventVariable && match("получить")) {
                expect("игрока");
                return {TokenKind::punctuation, "игрок", token.position};
            }
            return token;
        }
        fail("выражение");
    }
    Statement statement(const Handler& handler) {
        Statement result{StatementKind::define, current(), Type::infer, {}};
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
        } else if (current().kind == TokenKind::word && tokens[cursor + 1].kind == TokenKind::word
            && tokens[cursor + 1].text == "отправить") {
            result.kind = StatementKind::send;
            result.name = identifier();
            expect("отправить");
            expect("сообщение");
        } else if (match("пусть")) result.name = identifier();
        else if (match("строка")) { result.type = Type::string; result.name = identifier(); }
        else if (match("целое")) { result.type = Type::integer; result.name = identifier(); }
        else if (match("логическое")) { result.type = Type::boolean; result.name = identifier(); }
        else if (match("Игрок")) { result.type = Type::player; result.name = identifier(); }
        else if (match("журнал")) { expect("вывести"); result.kind = StatementKind::log; }
        else if (match("вывести")) result.kind = StatementKind::log;
        else if (match("напечатать")) result.kind = StatementKind::print;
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
        do { result.expression.terms.push_back(term(handler)); } while (match("плюс") || match("+"));
        line();
        return result;
    }
};
}

Class parse(std::vector<Token> tokens) { return Parser(std::move(tokens)).run(); }
}
