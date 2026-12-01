#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace fns::cmdgen {

enum class TokenKind {
    Identifier,
    Number,
    String,
    Punct,
    End,
};

struct Token {
    TokenKind kind = TokenKind::End;
    std::string text;
    std::size_t offset = 0;
};

// 轻量词法器：跳过空白、注释与预处理行，产出后续解析所需的令牌序列。
class Lexer {
public:
    explicit Lexer(std::string_view source);

    std::vector<Token> tokenize() const;

private:
    std::string_view source_;
};

}  // namespace fns::cmdgen
