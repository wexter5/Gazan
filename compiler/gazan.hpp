#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <istream>
#include <ostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace gazan {
struct Position {
    std::uint32_t line = 1;
    std::uint32_t column = 1;
};

struct Diagnostic : std::runtime_error {
    Position position;
    Diagnostic(Position where, const std::string& message)
        : std::runtime_error(message), position(where) {}
};

enum class TokenKind { word, string, number, decimal, punctuation, requestBody, argumentCount, argument, input, newline, end };
struct Token {
    TokenKind kind;
    std::string text;
    Position position;
};

std::vector<Token> lex(const std::string& source);

enum class Type { infer, string, integer, boolean, player, java };
enum class HandlerKind : std::uint8_t { enable, disable, command, join, request, main, event, callback };
enum class StatementKind { define, log, send, spawn, randomTeleport, reply, modelReply, print, exit, evaluate, result, condition, assign, whileLoop, repeat };
enum class TermKind { atom, javaClass, construct, proxy, cast, method, field, index, group, compare, botCall };

struct BotFunction {
    std::string_view name;
    unsigned arity;
};
// Bytecode operand indexes. Append new functions to preserve existing IDs.
inline constexpr std::array botFunctions{
    BotFunction{"discordGetMe", 0}, BotFunction{"discordSend", 2}, BotFunction{"discordMessages", 1},
    BotFunction{"telegramGetMe", 0}, BotFunction{"telegramSend", 2}, BotFunction{"telegramUpdates", 1}
};
struct Expression;
struct Term {
    Token token;
    TermKind kind = TermKind::atom;
    std::vector<Expression> args;
};
struct Expression {
    std::vector<Term> terms;
};
struct Statement {
    StatementKind kind;
    Token name;
    Type type;
    Expression expression;
    std::uint32_t operand = 0;
    std::vector<Statement> yes;
    std::vector<Statement> no;
};
struct Handler {
    HandlerKind kind;
    Token name;
    std::string permission;
    std::string eventVariable;
    std::vector<Statement> statements;
    bool english = false;
    std::vector<Token> parameters;
};
struct ClassImport {
    Token name;
    bool library;
};
struct Class {
    Token name;
    std::string package;
    bool plugin = false;
    std::vector<std::string> imports;
    std::vector<Handler> handlers;
    std::vector<ClassImport> classes;
    std::string pluginVersion;
};

Class parse(std::vector<Token> tokens);

enum class Op : std::uint8_t { string = 1, integer, boolean, load, store, player, add, log, send, halt, spawn, randomTeleport, requestBody, reply, modelReply, argumentCount, argument, input, print, exit,
    javaClass, javaNew, javaProxy, javaCast, javaCall, javaField, javaIndex, javaContext, javaNull, javaDecimal, discard, result, jumpFalse, jump, compare, botCall, assign, loopStart, loopBack };
inline constexpr std::array<std::string_view, 6> comparisons{"==", "!=", "<", "<=", ">", ">="};
struct Instruction {
    Op op;
    std::uint32_t operand;
    std::uint32_t line;
};
struct Method {
    HandlerKind kind;
    std::string name;
    std::string permission;
    std::uint16_t localCount = 0;
    std::vector<Instruction> code;
};
struct Module {
    std::string name;
    std::string package;
    std::vector<std::string> imports;
    std::vector<std::string> constants;
    std::vector<Method> methods;
    std::uint16_t version = 1;
    std::string pluginVersion;
};

bool validRoute(std::string_view route);
bool validModel(std::string_view model);
bool validCommand(const std::string& name, const std::string& permission);
bool validJavaName(std::string_view name);
bool validCallback(std::string_view name);
bool validEventOptions(std::string_view options);
Module compile(const Class& source);
void foldConstants(std::vector<Instruction>& code);
void write(std::ostream& out, const Module& module);
Module read(std::istream& in);
void inspect(std::ostream& out, const Module& module);
}
