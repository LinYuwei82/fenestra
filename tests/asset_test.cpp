// 资源提供者单元测试：app:// URL 解析、MIME 映射、目录越界拒绝与内存资源读取。
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <string_view>
#include <system_error>

#include "fns/kernel/asset.h"

namespace {

int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (false)

bool path_is(std::string_view url, std::string_view expected) {
    const auto path = fns::kernel::asset_path_from_url(url);
    return path.has_value() && *path == expected;
}

void test_url_parse() {
    CHECK(path_is("app://localhost/index.html", "index.html"));
    CHECK(path_is("app://localhost/assets/app.js?v=1", "assets/app.js"));
    CHECK(path_is("app://localhost/a%20b.css", "a b.css"));
    CHECK(path_is("app://localhost", "index.html"));
    CHECK(path_is("app://localhost/", "index.html"));
    // 目录式 URL 回退到目录下的 index.html。
    CHECK(path_is("app://localhost/xiaotu/", "xiaotu/index.html"));
    CHECK(path_is("app://localhost/xiaotu/?v=1", "xiaotu/index.html"));

    CHECK(!fns::kernel::asset_path_from_url("https://localhost/index.html").has_value());
    CHECK(!fns::kernel::asset_path_from_url("app://localhost/../secret").has_value());
    CHECK(!fns::kernel::asset_path_from_url("app://localhost/%2e%2e/secret").has_value());
    CHECK(!fns::kernel::asset_path_from_url("app://localhost/%zz").has_value());
    CHECK(!fns::kernel::asset_path_from_url("app://localhost/a\\b.js").has_value());
}

void test_mime_types() {
    CHECK(fns::kernel::mime_type_for("index.html") == "text/html");
    CHECK(fns::kernel::mime_type_for("app.JS") == "text/javascript");
    CHECK(fns::kernel::mime_type_for("theme.css") == "text/css");
    CHECK(fns::kernel::mime_type_for("font.woff2") == "font/woff2");
    CHECK(fns::kernel::mime_type_for("logo.svg") == "image/svg+xml");
    // 目录式路径与无扩展名路径按目录推断为 HTML。
    CHECK(fns::kernel::mime_type_for("xiaotu/") == "text/html");
    CHECK(fns::kernel::mime_type_for("xiaotu") == "text/html");
    CHECK(fns::kernel::mime_type_for("archive.unknown") == "application/octet-stream");
}

class TempDir {
   public:
    TempDir() {
        std::error_code ec;
        path_ = std::filesystem::temp_directory_path(ec) / "fenestra-asset-test";
        std::filesystem::remove_all(path_, ec);
        std::filesystem::create_directories(path_ / "assets", ec);
    }

    ~TempDir() {
        std::error_code ec;
        std::filesystem::remove_all(path_, ec);
    }

    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;

    const std::filesystem::path& path() const { return path_; }

   private:
    std::filesystem::path path_;
};

void write_file(const std::filesystem::path& path, std::string_view content) {
    std::ofstream out(path, std::ios::binary);
    out << content;
}

void test_directory_provider() {
    TempDir dir;
    write_file(dir.path() / "index.html", "<h1>home</h1>");
    write_file(dir.path() / "assets" / "app.js", "console.log(1)");
    std::filesystem::create_directories(dir.path() / "xiaotu");
    write_file(dir.path() / "xiaotu" / "index.html", "<h1>xiaotu</h1>");

    const auto provider = fns::kernel::make_directory_asset_provider(dir.path());
    const auto home = provider->load("index.html");
    CHECK(home.has_value() && *home == "<h1>home</h1>");
    CHECK(provider->load("./index.html") == home);
    CHECK(provider->load("assets/app.js") == std::string("console.log(1)"));
    CHECK(provider->load("xiaotu") == std::string("<h1>xiaotu</h1>"));
    CHECK(provider->load("xiaotu/") == std::string("<h1>xiaotu</h1>"));

    CHECK(!provider->load("missing.html").has_value());
    CHECK(!provider->load("../index.html").has_value());
    CHECK(!provider->load("assets/../../index.html").has_value());
    CHECK(!provider->load("/etc/passwd").has_value());
    CHECK(!provider->load("C:/windows/system32/drivers/etc/hosts").has_value());
}

void test_memory_provider() {
    std::map<std::string, std::string> assets{
        {"index.html", "<p>mem</p>"},
        {"xiaotu/index.html", "<p>dir</p>"},
        {"../evil.js", "bad"},
    };
    const auto provider = fns::kernel::make_memory_asset_provider(std::move(assets));
    CHECK(provider->load("index.html") == std::string("<p>mem</p>"));
    CHECK(provider->load("xiaotu") == std::string("<p>dir</p>"));
    CHECK(provider->load("xiaotu/index.html") == std::string("<p>dir</p>"));
    CHECK(!provider->load("missing.js").has_value());
    CHECK(!provider->load("../evil.js").has_value());
}

}  // namespace

int main() {
    test_url_parse();
    test_mime_types();
    test_directory_provider();
    test_memory_provider();

    std::printf("asset_test: %s\n", g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
