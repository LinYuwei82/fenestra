#include "fns/kernel/fs_scope.h"

#include <algorithm>
#include <cctype>
#include <mutex>
#include <system_error>

namespace fns::kernel {

namespace fs = std::filesystem;

std::string FsTemporaryScope::key_for(const fs::path& path) {
    std::error_code ec;
    fs::path canonical = fs::weakly_canonical(path, ec);
    if (ec) {
        canonical = path.lexically_normal();
    }
    // generic_string 统一分隔符为 '/'，避免对话框与命令侧反斜杠差异。
    std::string text = canonical.generic_string();
#if defined(_WIN32)
    // Windows 路径大小写不敏感；仅折 ASCII 大小写，多字节 UTF-8 字节不受影响。
    std::transform(text.begin(), text.end(), text.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
#endif
    return text;
}

void FsTemporaryScope::add(const fs::path& path) {
    const std::string key = key_for(path);
    std::unique_lock lock(mutex_);
    if (keys_.insert(key).second) {
        order_.push_back(key);
        while (order_.size() > kMaxPaths) {
            keys_.erase(order_.front());
            order_.pop_front();
        }
        return;
    }
    // 已存在：移到队尾刷新存活期（重复选中说明仍在被使用）。
    const auto pos = std::find(order_.begin(), order_.end(), key);
    if (pos != order_.end()) {
        order_.erase(pos);
        order_.push_back(key);
    }
}

void FsTemporaryScope::add(const std::vector<fs::path>& paths) {
    for (const fs::path& path : paths) {
        add(path);
    }
}

bool FsTemporaryScope::contains(const fs::path& path) const {
    const std::string key = key_for(path);
    std::shared_lock lock(mutex_);
    return keys_.contains(key);
}

std::size_t FsTemporaryScope::size() const {
    std::shared_lock lock(mutex_);
    return keys_.size();
}

void FsTemporaryScope::clear() {
    std::unique_lock lock(mutex_);
    keys_.clear();
    order_.clear();
}

}  // namespace fns::kernel
