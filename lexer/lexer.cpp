#include "compiler/gazan.hpp"

#include <string_view>

namespace gazan {
namespace {
bool letter(char32_t point) {
    return (point >= U'a' && point <= U'z') || (point >= U'A' && point <= U'Z')
        || (point >= U'А' && point <= U'я') || point == U'Ё' || point == U'ё'
        || point == U'_';
}
bool digit(char32_t point) { return point >= U'0' && point <= U'9'; }

class Lexer {
public:
    explicit Lexer(std::string_view source) : source(source) {
        if (source.starts_with("\xEF\xBB\xBF")) offset = 3;
    }

    std::vector<Token> run() {
        std::vector<Token> tokens;
        while (offset < source.size()) {
            const auto start = offset;
            const auto where = position;
            const auto point = take();
            if (point == U' ' || point == U'\t') continue;
            if (point == U'\n' || point == U'\r') {
                if (point == U'\r' && peek() == U'\n') take();
                position = {where.line + 1, 1};
                tokens.push_back({TokenKind::newline, {}, where});
            } else if (point == U'#' || (point == U'/' && peek() == U'/')) {
                while (offset < source.size() && peek() != U'\n' && peek() != U'\r') take();
            } else if (point == U'"') {
                tokens.push_back({TokenKind::string, quoted(where), where});
            } else if (letter(point) || digit(point)) {
                const auto kind = letter(point) ? TokenKind::word : TokenKind::number;
                while (digit(peek()) || (kind == TokenKind::word && letter(peek()))) take();
                auto numberKind = kind;
                if (kind == TokenKind::number && peek() == U'.' &&
                    offset + 1 < source.size() && digit(source[offset + 1])) {
                    take();
                    while (digit(peek())) take();
                    numberKind = TokenKind::decimal;
                }
                tokens.push_back({numberKind, std::string(source.substr(start, offset - start)), where});
            } else if (point < 128 && std::string_view(":.=+-(),[]{};!<>").find(static_cast<char>(point)) != std::string_view::npos) {
                if ((point == U'=' || point == U'!' || point == U'<' || point == U'>') && peek() == U'=') take();
                tokens.push_back({TokenKind::punctuation, std::string(source.substr(start, offset - start)), where});
            } else {
                throw Diagnostic(where, "GZ1001: неожиданный символ.");
            }
        }
        tokens.push_back({TokenKind::end, {}, position});
        return tokens;
    }

private:
    std::string_view source;
    std::size_t offset = 0;
    Position position;

    char32_t decode(std::size_t& cursor) const {
        if (cursor == source.size()) return 0;
        const auto lead = static_cast<unsigned char>(source[cursor++]);
        if (lead < 128) return lead;
        int count = lead >= 0xF0 ? 3 : lead >= 0xE0 ? 2 : 1;
        if (lead < 0xC2 || lead > 0xF4 || cursor + count > source.size())
            throw Diagnostic(position, "GZ1001: неверная последовательность UTF-8.");
        char32_t point = lead & (0x7F >> (count + 1));
        const char32_t minimum = count == 1 ? 0x80 : count == 2 ? 0x800 : 0x10000;
        for (int i = 0; i < count; ++i) {
            const auto continuation = static_cast<unsigned char>(source[cursor++]);
            if ((continuation & 0xC0) != 0x80)
                throw Diagnostic(position, "GZ1001: неверная последовательность UTF-8.");
            point = (point << 6) | (continuation & 0x3F);
        }
        if (point < minimum || point > 0x10FFFF || (point >= 0xD800 && point <= 0xDFFF))
            throw Diagnostic(position, "GZ1001: неверная последовательность UTF-8.");
        return point;
    }

    char32_t peek() const { auto cursor = offset; return decode(cursor); }
    char32_t take() { auto point = decode(offset); ++position.column; return point; }

    std::string quoted(Position where) {
        std::string value;
        while (offset < source.size()) {
            const auto start = offset;
            const auto point = take();
            if (point == U'"') return value;
            if (point == U'\r' || point == U'\n' || point == 0) break;
            if (point != U'\\') {
                value.append(source.substr(start, offset - start));
                continue;
            }
            switch (take()) {
                case U'n': value.push_back('\n'); break;
                case U't': value.push_back('\t'); break;
                case U'"': value.push_back('"'); break;
                case U'\\': value.push_back('\\'); break;
                default: throw Diagnostic(position, "GZ1001: неизвестная escape-последовательность.");
            }
        }
        throw Diagnostic(where, "GZ1001: незакрытая строка.");
    }
};
}

std::vector<Token> lex(const std::string& source) { return Lexer(source).run(); }
}
