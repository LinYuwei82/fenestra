#include "templates_common.h"

#include <fstream>
#include <system_error>

#include "fns/kernel/version.h"

namespace fns::cli::detail {
namespace {

constexpr std::string_view kNameToken = "@NAME@";
constexpr std::string_view kSlugToken = "@SLUG@";
constexpr std::string_view kClientVersionToken = "@FNS_CLIENT_VERSION@";

}  // namespace

std::string replace_all(std::string_view text, std::string_view token, std::string_view value) {
    std::string out;
    out.reserve(text.size() + value.size());
    std::size_t pos = 0;
    while (pos < text.size()) {
        const std::size_t found = text.find(token, pos);
        if (found == std::string_view::npos) {
            out.append(text.substr(pos));
            break;
        }
        out.append(text.substr(pos, found - pos));
        out.append(value);
        pos = found + token.size();
    }
    return out;
}

std::string slugify(std::string_view name) {
    // npm 包名只允许小写字母、数字与连字符，且不能以分隔符开头/结尾。
    // 把连续非法字符折叠成一个 '-'，再裁掉首尾，避免目录名 "." 退化成 "-"。
    std::string slug;
    slug.reserve(name.size());
    bool separator = false;
    for (const char raw : name) {
        char c = raw;
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
        const bool word = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
        if (word) {
            if (separator && !slug.empty()) {
                slug.push_back('-');
            }
            separator = false;
            slug.push_back(c);
        } else {
            separator = true;
        }
    }
    if (slug.empty()) {
        slug = "my-fenestra";
    }
    return slug;
}

bool write_text(const std::filesystem::path& path, std::string_view content) {
    std::error_code code;
    std::filesystem::create_directories(path.parent_path(), code);
    std::ofstream out(path, std::ios::binary);
    if (!out) {
        return false;
    }
    out << content;
    return static_cast<bool>(out);
}

std::string client_dependency_version() {
    // npm 包在正式 release 时按 tag 发布；模板跟随内核的稳定 major.minor.patch，
    // 不直接使用 beta tag（beta 不发布到 npm）。0.x 的 caret 允许兼容的 0.1.x。
    return "^" + std::string(fns::kernel::kVersionString);
}

bool write_files(const std::vector<TemplateFile>& files, const std::filesystem::path& frontend,
                 const std::string& app_name) {
    const std::string slug = slugify(app_name);
    const std::string client_version = client_dependency_version();
    for (const TemplateFile& file : files) {
        std::string content =
            replace_all(replace_all(file.content, kNameToken, app_name), kSlugToken, slug);
        content = replace_all(content, kClientVersionToken, client_version);
        if (!write_text(frontend / file.path, content)) {
            return false;
        }
    }
    return true;
}

// 所有 Vite 模板共用的开发态配置：只放宽回环地址的 CSP，并写死 server.host。
constexpr std::string_view kViteConfigTemplate = R"JS(import { defineConfig } from "vite";
@IMPORT@
// 开发态 CSP：只放宽到回环地址（与内核 kDevLoopbackCsp 保持一致）。
const devCsp = [
  "default-src 'self'",
  "script-src 'self' 'unsafe-inline' http://127.0.0.1:* http://localhost:*",
  "style-src 'self' 'unsafe-inline'",
  "img-src 'self' data:",
  "connect-src 'self' ws://127.0.0.1:* ws://localhost:* http://127.0.0.1:* http://localhost:*",
  "object-src 'none'",
  "base-uri 'none'",
  "frame-ancestors 'none'",
].join("; ");

const fenestraDevCsp = {
  name: "fenestra-dev-csp",
  apply: "serve",
  transformIndexHtml(html) {
    return html.replace(
      "</head>",
      `<meta http-equiv="Content-Security-Policy" content="${devCsp}"></head>`
    );
  },
};

export default defineConfig({
  base: "./",
  // 硬性绑定回环地址：禁止 0.0.0.0 把开发服务器暴露到局域网。
  server: { host: "127.0.0.1", strictPort: true },
  plugins: [@PLUGINS@],
  build: { outDir: "dist" },
});
)JS";

std::string make_vite_config(std::string_view import_line, std::string_view plugins) {
    std::string config(kViteConfigTemplate);
    config = replace_all(config, "@IMPORT@", import_line);
    return replace_all(config, "@PLUGINS@", plugins);
}

const std::string_view kFnsDts =
    R"TS(// window.__fns 由内核注入页面（IPC 桥），前端经它调用 C++ 命令与订阅事件。
declare global {
  interface Window {
    __fns: {
      invoke<T = unknown>(method: string, payload?: unknown): Promise<T>;
      onEvent(handler: (topic: string, payload: string) => void): void;
    };
  }
}

export {};
)TS";

}  // namespace fns::cli::detail
