// 国际化：语言切换、回退链、缺失键与文件加载。
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>

#include "fns/kernel/i18n.h"

namespace {

namespace fs = std::filesystem;

int g_failures = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++g_failures;                                                        \
        }                                                                        \
    } while (false)

}  // namespace

int main() {
    using fns::kernel::Translator;

    Translator translator;
    translator.add_messages("en", {{"hello", "Hello"}, {"only.en", "English only"}});
    translator.add_messages("zh-CN", {{"hello", "你好"}});

    translator.set_locale("zh-CN");
    CHECK(translator.locale() == "zh-CN");
    CHECK(translator.tr("hello") == "你好");
    // 当前语言缺失时回退到 en。
    CHECK(translator.tr("only.en") == "English only");
    // 回退语言也缺失时返回键本身。
    CHECK(translator.tr("missing.key") == "missing.key");
    CHECK(translator.message_count("en") == 2);
    CHECK(translator.message_count("zh-CN") == 1);
    CHECK(translator.message_count("fr") == 0);

    // 自定义回退语言。
    translator.add_messages("ja", {{"hello", "こんにちは"}});
    translator.set_fallback("ja");
    translator.set_locale("fr");
    CHECK(translator.tr("hello") == "こんにちは");

    // 文件加载：key=value 行格式，忽略注释与空行。
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const fs::path dir = fs::temp_directory_path() / ("fns-i18n-" + std::to_string(stamp));
    std::error_code ec;
    fs::create_directories(dir, ec);
    const fs::path file = dir / "fr.txt";
    {
        std::ofstream out(file, std::ios::binary);
        out << "# French\nhello = Bonjour\n\nbye=Au revoir\n";
    }
    CHECK(translator.load_file("fr", file));
    translator.set_locale("fr");
    CHECK(translator.tr("hello") == "Bonjour");
    CHECK(translator.tr("bye") == "Au revoir");
    CHECK(!translator.load_file("fr", dir / "missing.txt"));

    fs::remove_all(dir, ec);

    std::printf("i18n_test: %s\n", g_failures == 0 ? "ALL PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
