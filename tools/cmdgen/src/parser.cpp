#include "cmdgen/parser.h"

#include <span>
#include <utility>
#include <vector>

#include "cmdgen/lexer.h"
#include "cmdgen/type_map.h"

namespace fns::cmdgen {
namespace {

bool is_ident(const Token& token) noexcept {
    return token.kind == TokenKind::Identifier;
}

bool is_punct(const Token& token, std::string_view text) noexcept {
    return token.kind == TokenKind::Punct && token.text == text;
}

std::string join_type(std::span<const Token> tokens) {
    std::string out;
    for (std::size_t i = 0; i < tokens.size(); ++i) {
        if (i > 0) {
            const bool prev_word = tokens[i - 1].kind == TokenKind::Identifier ||
                                   tokens[i - 1].kind == TokenKind::Number;
            const bool curr_word = tokens[i].kind == TokenKind::Identifier ||
                                   tokens[i].kind == TokenKind::Number;
            if (prev_word && curr_word) {
                out.push_back(' ');
            }
        }
        out += tokens[i].text;
    }
    return out;
}

class Parser {
public:
    explicit Parser(std::vector<Token> tokens) : tokens_(std::move(tokens)) {}

    std::expected<Module, ParseError> parse() {
        Module module;
        while (!at_end()) {
            const Token& token = peek();
            if (is_ident(token) && token.text == "FNS_COMMAND") {
                ++pos_;
                auto command = parse_command(Attributes{});
                if (!command) {
                    return std::unexpected(command.error());
                }
                module.commands.push_back(std::move(*command));
            } else if (is_ident(token) && token.text == "FNS_COMMAND_ARGS") {
                ++pos_;
                auto attrs = parse_attributes();
                if (!attrs) {
                    return std::unexpected(attrs.error());
                }
                auto command = parse_command(*attrs);
                if (!command) {
                    return std::unexpected(command.error());
                }
                module.commands.push_back(std::move(*command));
            } else if (is_ident(token) && token.text == "struct") {
                auto decl = parse_struct();
                if (!decl) {
                    return std::unexpected(decl.error());
                }
                module.structs.push_back(std::move(*decl));
            } else {
                ++pos_;
            }
        }
        return module;
    }

private:
    const Token& peek(std::size_t ahead = 0) const {
        const std::size_t index = pos_ + ahead;
        return index < tokens_.size() ? tokens_[index] : tokens_.back();
    }

    bool at_end() const { return peek().kind == TokenKind::End; }

    const Token& advance() {
        const Token& token = tokens_[pos_];
        if (pos_ + 1 < tokens_.size()) {
            ++pos_;
        }
        return token;
    }

    ParseError error(std::string message) const {
        return ParseError{std::move(message), peek().offset};
    }

    std::expected<Attributes, ParseError> parse_attributes() {
        Attributes attrs;
        if (!is_punct(peek(), "(")) {
            return std::unexpected(error("expected '(' after FNS_COMMAND_ARGS"));
        }
        ++pos_;

        while (!at_end() && !is_punct(peek(), ")")) {
            if (is_punct(peek(), ",")) {
                ++pos_;
                continue;
            }
            if (!is_ident(peek())) {
                return std::unexpected(error("expected attribute name"));
            }
            const std::string key = advance().text;
            if (!is_punct(peek(), "=")) {
                return std::unexpected(error("expected '=' after attribute name"));
            }
            ++pos_;
            if (at_end()) {
                return std::unexpected(error("missing attribute value"));
            }
            const std::string value = advance().text;

            if (key == "thread") {
                attrs.thread = value;
            } else if (key == "capability") {
                attrs.capability = value;
            } else if (key == "timeout_ms") {
                try {
                    attrs.timeout_ms = std::stoi(value);
                } catch (...) {
                    return std::unexpected(error("timeout_ms is not an integer"));
                }
            } else if (key == "sync_ok") {
                if (value == "true") {
                    attrs.sync_ok = true;
                } else if (value == "false") {
                    attrs.sync_ok = false;
                } else {
                    return std::unexpected(error("sync_ok must be true or false"));
                }
            } else if (key == "interactive") {
                if (value == "true") {
                    attrs.interactive = true;
                } else if (value == "false") {
                    attrs.interactive = false;
                } else {
                    return std::unexpected(error("interactive must be true or false"));
                }
            } else {
                // 未知属性多半是拼写错误，静默忽略会让超时/线程语义悄悄失效。
                return std::unexpected(error(
                    "unknown attribute \"" + key +
                    "\"; supported: thread, capability, timeout_ms, sync_ok, interactive"));
            }
            if (is_punct(peek(), ",")) {
                ++pos_;
            }
        }

        if (!is_punct(peek(), ")")) {
            return std::unexpected(error("expected ')' after attributes"));
        }
        ++pos_;
        return attrs;
    }

    std::expected<CommandDecl, ParseError> parse_command(Attributes attrs) {
        // 上下文参数按词法形态识别（限定名是 5 个 token，join_type 后含空格，
        // 不能用规范化类型串比较）。CommandContext 必须恰为首位参数。
        std::size_t ctx_param_count = 0;
        for (std::size_t i = pos_; i + 1 < tokens_.size() && !is_punct(tokens_[i], ";") &&
                                    !is_punct(tokens_[i], "{");
             ++i) {
            std::size_t type_end = 0;  // 类型末 token（CommandContext）下标
            if (is_ident(tokens_[i]) && tokens_[i].text == "CommandContext") {
                type_end = i;
            } else if (is_ident(tokens_[i]) && tokens_[i].text == "fns" && i + 4 < tokens_.size() &&
                       is_punct(tokens_[i + 1], "::") && tokens_[i + 2].text == "kernel" &&
                       is_punct(tokens_[i + 3], "::") && tokens_[i + 4].text == "CommandContext") {
                type_end = i + 4;
            } else {
                continue;
            }
            ++ctx_param_count;
            // 前置 token 必须是参数表开括号：逗号/其它 token 说明它不是首参。
            if (!is_punct(tokens_[i - 1], "(")) {
                return std::unexpected(error(
                    "command declares CommandContext at a non-leading parameter; it must be the "
                    "first parameter (or remove it)"));
            }
            i = type_end;
        }
        if (ctx_param_count > 1) {
            return std::unexpected(error("command declares CommandContext more than once; "
                                         "declare it exactly once as the first parameter"));
        }

        std::vector<Token> signature;
        while (!at_end() && !is_punct(peek(), "(") && !is_punct(peek(), ";") &&
               !is_punct(peek(), "{")) {
            signature.push_back(advance());
        }
        if (at_end()) {
            return std::unexpected(error("unexpected end of declaration"));
        }
        if (!is_punct(peek(), "(")) {
            return std::unexpected(error("expected parameter list"));
        }

        std::size_t name_index = signature.size();
        for (std::size_t i = signature.size(); i-- > 0;) {
            if (is_ident(signature[i])) {
                name_index = i;
                break;
            }
        }
        if (name_index == signature.size() || name_index == 0) {
            return std::unexpected(error("missing function name or return type"));
        }

        CommandDecl command;
        command.attrs = std::move(attrs);
        command.name = signature[name_index].text;
        command.return_type =
            join_type(std::span<const Token>(signature.data(), name_index));

        auto params = parse_params();
        if (!params) {
            return std::unexpected(params.error());
        }
        command.params = std::move(*params);

        while (!at_end() && !is_punct(peek(), ";") && !is_punct(peek(), "{")) {
            ++pos_;
        }
        if (is_punct(peek(), ";")) {
            ++pos_;
        } else if (is_punct(peek(), "{")) {
            skip_braces();
        }
        return command;
    }

    std::expected<std::vector<Param>, ParseError> parse_params() {
        ++pos_;  // 跳过 '('
        std::vector<std::vector<Token>> segments;
        std::vector<Token> current;
        int angle = 0;
        int paren = 0;

        while (!at_end()) {
            const Token& token = peek();
            if (is_punct(token, ")") && paren == 0) {
                break;
            }
            if (is_punct(token, "<")) {
                ++angle;
            } else if (is_punct(token, ">") && angle > 0) {
                --angle;
            } else if (is_punct(token, "(")) {
                ++paren;
            } else if (is_punct(token, ")")) {
                if (paren > 0) {
                    --paren;
                }
            } else if (is_punct(token, ",") && angle == 0 && paren == 0) {
                segments.push_back(std::move(current));
                current.clear();
                ++pos_;
                continue;
            }
            current.push_back(advance());
        }
        if (!is_punct(peek(), ")")) {
            return std::unexpected(error("unterminated parameter list"));
        }
        ++pos_;
        if (!current.empty()) {
            segments.push_back(std::move(current));
        }

        std::vector<Param> params;
        for (auto& segment : segments) {
            if (segment.empty()) {
                continue;
            }
            if (segment.size() == 1 && is_ident(segment[0]) && segment[0].text == "void") {
                continue;
            }
            std::size_t name_index = segment.size();
            for (std::size_t i = segment.size(); i-- > 0;) {
                if (is_ident(segment[i])) {
                    name_index = i;
                    break;
                }
            }
            if (name_index == segment.size() || name_index == 0) {
                return std::unexpected(error("parameter missing name or type"));
            }
            Param param;
            param.name = segment[name_index].text;
            param.type = join_type(std::span<const Token>(segment.data(), name_index));
            param.is_context = is_command_context_type(strip_cv_ref(param.type));
            params.push_back(std::move(param));
        }
        return params;
    }

    std::expected<StructDecl, ParseError> parse_struct() {
        ++pos_;  // 跳过 struct
        if (!is_ident(peek())) {
            return std::unexpected(error("expected struct name"));
        }
        StructDecl decl;
        decl.name = advance().text;
        if (!is_punct(peek(), "{")) {
            return std::unexpected(error("expected '{' after struct name"));
        }
        ++pos_;

        while (!at_end() && !is_punct(peek(), "}")) {
            std::vector<Token> field;
            while (!at_end() && !is_punct(peek(), ";") && !is_punct(peek(), "}")) {
                field.push_back(advance());
            }
            if (is_punct(peek(), ";")) {
                ++pos_;
            }
            add_field(field, decl);
        }
        if (!is_punct(peek(), "}")) {
            return std::unexpected(error("unterminated struct"));
        }
        ++pos_;
        if (is_punct(peek(), ";")) {
            ++pos_;
        }
        return decl;
    }

    void add_field(const std::vector<Token>& tokens, StructDecl& decl) {
        if (tokens.empty()) {
            return;
        }
        std::size_t equals = tokens.size();
        for (std::size_t i = 0; i < tokens.size(); ++i) {
            if (is_punct(tokens[i], "=")) {
                equals = i;
                break;
            }
        }
        const std::span<const Token> declaration(tokens.data(), equals);
        if (declaration.empty()) {
            return;
        }
        std::size_t name_index = declaration.size();
        for (std::size_t i = declaration.size(); i-- > 0;) {
            if (is_ident(declaration[i])) {
                name_index = i;
                break;
            }
        }
        if (name_index == declaration.size() || name_index == 0) {
            return;
        }
        Field field;
        field.name = declaration[name_index].text;
        field.type = join_type(declaration.first(name_index));
        if (equals < tokens.size()) {
            field.has_default = true;
            field.default_value = join_type(
                std::span<const Token>(tokens.data() + equals + 1, tokens.size() - equals - 1));
        }
        decl.fields.push_back(std::move(field));
    }

    void skip_braces() {
        int depth = 0;
        while (!at_end()) {
            if (is_punct(peek(), "{")) {
                ++depth;
            } else if (is_punct(peek(), "}")) {
                --depth;
                ++pos_;
                if (depth == 0) {
                    return;
                }
                continue;
            }
            ++pos_;
        }
    }

    std::vector<Token> tokens_;
    std::size_t pos_ = 0;
};

}  // namespace

std::expected<Module, ParseError> parse_module(std::string_view source) {
    Lexer lexer(source);
    Parser parser(lexer.tokenize());
    return parser.parse();
}

}  // namespace fns::cmdgen
