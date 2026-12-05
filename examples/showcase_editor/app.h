#pragma once
// showcase_editor 公共件（fenestra#11 WP-C）：文档状态（应用侧同步镜像＋落盘）、
// 路径 JSON 小工具、e2e 收口唤醒。线程纪律＝全部只在 UI 线程读写（自定义命令
// 一律 ExecOn::Main；file.opened 订阅在平台主线程回调；quit_guard 保存回调
// 按契约同线程）。
// 教学对照 mdpad 的缩小面（README 同步标注）：单文档、纯文本、无撤销栈、
// 无自动保存；对话框→临时放行链路保留内核原语义，e2e 以显式登记等价复现。

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

#include "fns/kernel/runtime.h"

namespace fns::showcase_editor {

// JSON 字符串转义（showcase 自足，同 showcase_clipboard 惯例）。
inline std::string json_escape(std::string_view text) {
    std::string out;
    out.reserve(text.size() + 8);
    for (const char ch : text) {
        switch (ch) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (static_cast<unsigned char>(ch) < 0x20) {
                    char buf[7];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned>(ch));
                    out += buf;
                } else {
                    out += ch;
                }
        }
    }
    return out;
}

// 取 {"key":"value" ...} 里的字符串字段；取不到返回空串。值域按「无内嵌引号」
// 处理——showcase 自造的 path/verdict 载荷都满足；页面回传的 temp 哨兵是纯 ASCII。
inline std::string parse_string_field(std::string_view payload, std::string_view key) {
    const std::string quoted = std::string("\"") + std::string(key) + "\"";
    const std::size_t pos = payload.find(quoted);
    if (pos == std::string_view::npos) {
        return {};
    }
    const std::size_t colon = payload.find(':', pos + quoted.size());
    if (colon == std::string_view::npos) {
        return {};
    }
    std::size_t i = colon + 1;
    while (i < payload.size() && (payload[i] == ' ' || payload[i] == '\t')) {
        ++i;
    }
    if (i >= payload.size() || payload[i] != '"') {
        return {};
    }
    ++i;
    std::string out;
    while (i < payload.size() && payload[i] != '"') {
        if (payload[i] == '\\' && i + 1 < payload.size()) {
            ++i;
        }
        out += payload[i];
        ++i;
    }
    return out;
}

// 取 ["a","b",…] 数组的首个字符串；与内核 file.opened 载荷形状一致（字符串数组）。
inline std::string parse_first_array_string(std::string_view payload) {
    const std::size_t open = payload.find('[');
    if (open == std::string_view::npos) {
        return {};
    }
    const std::size_t quote = payload.find('"', open + 1);
    if (quote == std::string_view::npos) {
        return {};
    }
    std::string out;
    for (std::size_t i = quote + 1; i < payload.size() && payload[i] != '"'; ++i) {
        if (payload[i] == '\\' && i + 1 < payload.size()) {
            ++i;
        }
        out += payload[i];
    }
    return out;
}

inline std::string path_json_array(const std::vector<std::string>& paths) {
    std::string out = "[";
    for (std::size_t i = 0; i < paths.size(); ++i) {
        if (i != 0) {
            out += ",";
        }
        out += "\"" + json_escape(paths[i]) + "\"";
    }
    out += "]";
    return out;
}

// 文档状态：当前路径＋同步镜像＋脏标记＋e2e 记账。仅 UI 线程读写。
// 「镜像」＝页面每次变更把全文推给应用（document.change），因此
// quit_guard 的同步保存回调可以直接落盘，不需要向页面要数据——这正是
// 框架级退出拦截对应用的要求（save 必须在 UI 线程同步完成）。
class EditorState {
   public:
    void set_scratch_dir(std::filesystem::path dir) {
        // generic_string：Windows 反斜杠转正斜杠，页面拼路径与 JSON 转义都省事。
        scratch_dir_ = dir.generic_string();
    }
    const std::string& scratch_dir() const noexcept { return scratch_dir_; }

    // 打开文档：记路径＋读入镜像＋清脏。文件读不到返回 false（调用方决定回错）。
    bool note_opened(const std::string& path) {
        std::ifstream in(std::filesystem::path(path), std::ios::binary);
        if (!in) {
            return false;
        }
        std::ostringstream buf;
        buf << in.rdbuf();
        current_path_ = path;
        mirror_ = buf.str();
        dirty_ = false;
        ++open_count_;
        return true;
    }

    void note_change(std::string text) {
        mirror_ = std::move(text);
        dirty_ = true;
    }

    // 同步落盘（quit_guard.save 与 document.save 共用，同一函数体＝headless
    // 分支验证的就是原生确认框「保存」按钮最终会调的那段逻辑）。
    bool save_now() {
        if (current_path_.empty()) {
            return false;
        }
        std::ofstream out(std::filesystem::path(current_path_),
                          std::ios::binary | std::ios::trunc);
        if (!out) {
            return false;
        }
        out << mirror_;
        out.flush();
        if (!out) {
            return false;
        }
        dirty_ = false;
        ++save_count_;
        return true;
    }

    // 另存为：把当前镜像写入新路径并切换文档（等价「对话框确认→放行→写入」
    // 链路的应用侧收口；调用方须已把 path 登记进临时放行表，语义对齐内核）。
    bool save_to_new_path(const std::string& path) {
        std::ofstream out(std::filesystem::path(path), std::ios::binary | std::ios::trunc);
        if (!out) {
            return false;
        }
        out << mirror_;
        out.flush();
        if (!out) {
            return false;
        }
        current_path_ = path;
        dirty_ = false;
        ++save_count_;
        return true;
    }

    std::string save_result_json() const {
        return std::string("{\"ok\":true,\"size\":") + std::to_string(mirror_.size()) +
               ",\"path\":\"" + json_escape(current_path_) + "\"}";
    }

    bool dirty() const noexcept { return dirty_; }
    int save_count() const noexcept { return save_count_; }
    int open_count() const noexcept { return open_count_; }
    const std::string& current_path() const noexcept { return current_path_; }
    const std::string& mirror() const noexcept { return mirror_; }

    // ---- e2e 记账 ----
    void note_verdict(std::string verdict) { js_verdict_ = std::move(verdict); }
    const std::string& js_verdict() const noexcept { return js_verdict_; }
    void expect_temp(std::string path, std::string body) {
        expected_temp_path_ = std::move(path);
        expected_temp_body_ = std::move(body);
    }
    const std::string& expected_temp_path() const noexcept { return expected_temp_path_; }
    const std::string& expected_temp_body() const noexcept { return expected_temp_body_; }

    // JS 收尾经 app.e2e_finish 置位，唤醒看门狗线程（避免固定 join 等待）。
    void wake() {
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            finished_ = true;
        }
        cv_.notify_all();
    }
    bool wait_for_finish(int ms) {
        std::unique_lock<std::mutex> lock(mutex_);
        return cv_.wait_for(lock, std::chrono::milliseconds(ms), [this] { return finished_; });
    }

    // 读盘探针（主进程收口判定用，不经命令面）。
    static std::string read_file(const std::string& path) {
        std::ifstream in(std::filesystem::path(path), std::ios::binary);
        if (!in) {
            return {};
        }
        std::ostringstream buf;
        buf << in.rdbuf();
        return buf.str();
    }
    static bool file_exists(const std::string& path) {
        std::error_code ec;
        return std::filesystem::is_regular_file(std::filesystem::path(path), ec);
    }

   private:
    std::string scratch_dir_;
    std::string current_path_;
    std::string mirror_;
    bool dirty_ = false;
    int save_count_ = 0;
    int open_count_ = 0;
    std::string js_verdict_;
    std::string expected_temp_path_;
    std::string expected_temp_body_;
    std::mutex mutex_;
    std::condition_variable cv_;
    bool finished_ = false;
};

// 应用命令注册（commands.cpp）。全部 ExecOn::Main。e2e 命令仅 --e2e 注册
// （普通运行不存在该命令面，网关 NotFound）。
void register_showcase_commands(fns::kernel::Runtime& runtime, EditorState& state, bool e2e_mode);

}  // namespace fns::showcase_editor
