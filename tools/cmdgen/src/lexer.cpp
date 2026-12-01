#include "cmdgen/lexer.h"

namespace fns::cmdgen {
namespace {

bool is_ident_start(char c) noexcept {
    const auto u = static_cast<unsigned char>(c);
    return (u >= 'a' && u <= 'z') || (u >= 'A' && u <= 'Z') || c == '_';
}

bool is_ident_char(char c) noexcept {
    const auto u = static_cast<unsigned char>(c);
    return is_ident_start(c) || (u >= '0' && u <= '9');
}

bool is_digit(char c) noexcept {
    return c >= '0' && c <= '9';
}

bool is_space(char c) noexcept {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

}  // namespace

Lexer::Lexer(std::string_view source) : source_(source) {}

std::vector<Token> Lexer::tokenize() const {
    std::vector<Token> tokens;
    const std::size_t n = source_.size();
    std::size_t i = 0;

    while (i < n) {
        const char c = source_[i];

        if (is_space(c)) {
            ++i;
            continue;
        }

        // 行注释
        if (c == '/' && i + 1 < n && source_[i + 1] == '/') {
            i += 2;
            while (i < n && source_[i] != '\n') {
                ++i;
            }
            continue;
        }

        // 块注释
        if (c == '/' && i + 1 < n && source_[i + 1] == '*') {
            i += 2;
            while (i + 1 < n && !(source_[i] == '*' && source_[i + 1] == '/')) {
                ++i;
            }
            i = (i + 1 < n) ? i + 2 : n;
            continue;
        }

        // 预处理行整体跳过（示例只用简单指令，不处理续行符）
        if (c == '#') {
            while (i < n && source_[i] != '\n') {
                ++i;
            }
            continue;
        }

        const std::size_t start = i;

        if (is_ident_start(c)) {
            ++i;
            while (i < n && is_ident_char(source_[i])) {
                ++i;
            }
            tokens.push_back({TokenKind::Identifier,
                              std::string(source_.substr(start, i - start)), start});
            continue;
        }

        if (is_digit(c)) {
            ++i;
            while (i < n && (is_digit(source_[i]) || source_[i] == '.')) {
                ++i;
            }
            tokens.push_back({TokenKind::Number,
                              std::string(source_.substr(start, i - start)), start});
            continue;
        }

        // 字符串字面量：只保留引号内的内容
        if (c == '"') {
            ++i;
            std::string value;
            while (i < n && source_[i] != '"') {
                if (source_[i] == '\\' && i + 1 < n) {
                    value.push_back(source_[i]);
                    value.push_back(source_[i + 1]);
                    i += 2;
                } else {
                    value.push_back(source_[i]);
                    ++i;
                }
            }
            if (i < n) {
                ++i;  // 跳过闭合引号
            }
            tokens.push_back({TokenKind::String, std::move(value), start});
            continue;
        }

        // 双字符运算符优先
        if (i + 1 < n) {
            const std::string_view pair(source_.data() + i, 2);
            if (pair == "::" || pair == "->" || pair == "&&" || pair == "||" ||
                pair == "<=" || pair == ">=" || pair == "==" || pair == "!=") {
                tokens.push_back({TokenKind::Punct, std::string(pair), start});
                i += 2;
                continue;
            }
        }

        tokens.push_back({TokenKind::Punct, std::string(1, c), start});
        ++i;
    }

    tokens.push_back({TokenKind::End, "", n});
    return tokens;
}

}  // namespace fns::cmdgen
