#pragma once

// 验收程序的共享支撑：命令行选项、结构化结果记录与页面字段解析。
#include <fstream>
#include <map>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace fns::examples::acceptance {

struct Options {
    std::string mode = "primary";
    std::string instance_id;
    std::string crash_app_id = "fenestra-accept";
    std::string crash_dir;
    std::string result;
    std::string a11y_name = "Fenestra Acceptance Window";
    std::string webview_name = "Fenestra Acceptance WebView";
    std::string deep_link_scheme = "fenestra-accept";
    std::vector<std::string> forwarded;
};

Options parse_options(int argc, char** argv);

std::map<std::string, std::string> parse_fields(std::string_view payload);

std::string field(const std::map<std::string, std::string>& fields, const char* key);

// 结构化结果记录：逐行写入并立即刷新，进程崩溃前已落盘的内容不会丢失。
class Recorder {
   public:
    explicit Recorder(std::string path);

    void state(std::string_view name, std::string_view detail = {});
    void event(std::string_view topic, std::string_view payload);
    void artifact(std::string_view name, std::string_view value);
    // required 为假时只记录事实，不影响总体结论（例如前台激活受桌面会话限制）。
    void check(std::string_view name, bool pass, std::string_view detail = {},
               bool required = true);
    void summary(std::string_view detail = {});
    bool passed() const { return passed_; }

   private:
    void line(const std::string& body);

    std::string path_;
    std::ofstream out_;
    mutable std::mutex mutex_;
    bool passed_ = true;
};

}  // namespace fns::examples::acceptance
