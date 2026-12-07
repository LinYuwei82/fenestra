#include "fns/updater/state.h"

#include <fstream>
#include <map>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "fns/updater/error.h"
#include "json.h"

namespace fns::updater {
namespace {

std::string cursor_key_id(const CursorKey& key) {
    return key.product + "\x1f" + key.format + "\x1f" + std::string(channel_name(key.channel));
}

std::string render_state(const std::map<std::string, ReleaseCursor>& cursors) {
    std::string out = "{\"cursors\":[";
    bool first = true;
    for (const auto& [id, cursor] : cursors) {
        // id 由 \x1f 分隔的三段拼成；写回时拆开存字段，读回时按同样顺序重组。
        const auto split = id.find('\x1f');
        const auto split2 = id.rfind('\x1f');
        const std::string product = id.substr(0, split);
        const std::string format = id.substr(split + 1, split2 - split - 1);
        const std::string channel = id.substr(split2 + 1);
        if (!first) {
            out += ",";
        }
        first = false;
        out += "{\"product\":" + json::quote(product) + ",\"format\":" + json::quote(format) +
               ",\"channel\":" + json::quote(channel) + ",\"seq\":" + std::to_string(cursor.seq) +
               ",\"version\":" + json::quote(cursor.version) + "}";
    }
    out += "]}";
    return out;
}

std::expected<std::map<std::string, ReleaseCursor>, UpdateError> parse_state(
    std::string_view text) {
    std::map<std::string, ReleaseCursor> cursors;
    if (text.empty()) {
        return cursors;  // 空文件＝空状态（首次运行前的占位）
    }
    auto root = json::parse(text);
    if (!root || root->type != json::Value::Type::Object) {
        return std::unexpected(UpdateError::InvalidManifest);
    }
    const auto* items = root->find("cursors");
    if (items == nullptr) {
        return std::unexpected(UpdateError::InvalidManifest);
    }
    if (items->type != json::Value::Type::Array) {
        return std::unexpected(UpdateError::InvalidManifest);
    }
    for (const auto& item : items->items) {
        if (item.type != json::Value::Type::Object) {
            return std::unexpected(UpdateError::InvalidManifest);
        }
        const auto* seq = item.find("seq");
        auto seq_value = seq == nullptr ? std::nullopt : json::as_uint(*seq);
        const auto* version = item.find("version");
        auto version_text = version == nullptr ? std::nullopt : json::as_string(*version);
        if (!seq_value || !version_text) {
            return std::unexpected(UpdateError::InvalidManifest);
        }
        CursorKey key;
        bool invalid = false;
        if (const auto product = json::optional_string(item, "product", invalid)) {
            key.product = std::string(*product);
        }
        if (const auto format = json::optional_string(item, "format", invalid)) {
            key.format = std::string(*format);
        }
        std::string channel = "stable";
        if (const auto name = json::optional_string(item, "channel", invalid)) {
            channel = std::string(*name);
        }
        auto parsed_channel = parse_channel(channel);
        if (invalid || !parsed_channel) {
            return std::unexpected(UpdateError::InvalidManifest);
        }
        key.channel = *parsed_channel;
        cursors[cursor_key_id(key)] = ReleaseCursor{*seq_value, std::string(*version_text)};
    }
    return cursors;
}

}  // namespace

std::expected<ReplayVerdict, UpdateError> judge_release(const ReleaseCursor& cursor,
                                                        std::uint64_t seq,
                                                        std::string_view version) {
    // seq==0 是「从未提交」的哨兵值，清单不得占用；占用即形态非法。
    if (seq == 0) {
        return std::unexpected(UpdateError::InvalidManifest);
    }
    if (cursor.seq == 0) {
        return ReplayVerdict::Accept;  // 无历史证据＝首版直接接受
    }
    if (seq < cursor.seq) {
        return ReplayVerdict::Rejected;  // 序号回退
    }
    if (seq > cursor.seq) {
        return ReplayVerdict::Accept;
    }
    // 同序号：必须有版本证据才能区分「幂等重取」与「同序号换包」。
    if (cursor.version.empty()) {
        return std::unexpected(UpdateError::CursorVersionMissing);
    }
    if (cursor.version == version) {
        return ReplayVerdict::AlreadySeen;
    }
    return ReplayVerdict::Rejected;
}

namespace {

class InMemoryStore final : public ReleaseStateStore {
   public:
    std::expected<ReleaseCursor, UpdateError> last_seen(const CursorKey& key) const override {
        const auto it = cursors_.find(cursor_key_id(key));
        if (it == cursors_.end()) {
            return ReleaseCursor{};
        }
        return it->second;
    }

    std::expected<void, UpdateError> commit(const CursorKey& key,
                                            const ReleaseCursor& cursor) override {
        const auto id = cursor_key_id(key);
        const auto it = cursors_.find(id);
        // 游标只增不回：同序号要求版本一致，更小序号一律拒绝。
        if (it != cursors_.end()) {
            if (cursor.seq < it->second.seq) {
                return std::unexpected(UpdateError::ReplayDetected);
            }
            if (cursor.seq == it->second.seq && !it->second.version.empty() &&
                it->second.version != cursor.version) {
                return std::unexpected(UpdateError::ReplayDetected);
            }
        }
        cursors_[id] = cursor;
        return {};
    }

   private:
    std::map<std::string, ReleaseCursor> cursors_;
};

// 文件实现：读一次缓存到内存，commit 时整表原子重写；跨线程由宿主串行化或注入自己的 store。
class FileStore final : public ReleaseStateStore {
   public:
    explicit FileStore(std::filesystem::path path) : path_(std::move(path)) {}

    std::expected<ReleaseCursor, UpdateError> last_seen(const CursorKey& key) const override {
        std::lock_guard<std::mutex> lock(mutex_);
        auto cursors = load_locked();
        if (!cursors) {
            return std::unexpected(cursors.error());
        }
        const auto it = cursors->find(cursor_key_id(key));
        if (it == cursors->end()) {
            return ReleaseCursor{};
        }
        return it->second;
    }

    std::expected<void, UpdateError> commit(const CursorKey& key,
                                            const ReleaseCursor& cursor) override {
        std::lock_guard<std::mutex> lock(mutex_);
        auto cursors = load_locked();
        if (!cursors) {
            return std::unexpected(cursors.error());
        }
        const auto id = cursor_key_id(key);
        const auto it = cursors->find(id);
        if (it != cursors->end()) {
            if (cursor.seq < it->second.seq) {
                return std::unexpected(UpdateError::ReplayDetected);
            }
            if (cursor.seq == it->second.seq && !it->second.version.empty() &&
                it->second.version != cursor.version) {
                return std::unexpected(UpdateError::ReplayDetected);
            }
        }
        (*cursors)[id] = cursor;
        return write_file_atomic(path_, render_state(*cursors));
    }

   private:
    // 文件不存在＝空状态；存在但读不动或形态非法＝InvalidManifest（不静默当空）。
    std::expected<std::map<std::string, ReleaseCursor>, UpdateError> load_locked() const {
        std::ifstream input(path_, std::ios::binary);
        if (!input) {
            return std::map<std::string, ReleaseCursor>{};
        }
        std::string text;
        input.seekg(0, std::ios::end);
        text.resize(static_cast<std::size_t>(input.tellg()));
        input.seekg(0, std::ios::beg);
        if (!text.empty()) {
            input.read(text.data(), static_cast<std::streamsize>(text.size()));
            if (!input) {
                return std::unexpected(UpdateError::IoError);
            }
        }
        return parse_state(text);
    }

    std::filesystem::path path_;
    mutable std::mutex mutex_;
};

}  // namespace

std::shared_ptr<ReleaseStateStore> make_in_memory_release_state_store() {
    return std::make_shared<InMemoryStore>();
}

std::shared_ptr<ReleaseStateStore> make_file_release_state_store(std::filesystem::path path) {
    return std::make_shared<FileStore>(std::move(path));
}

std::expected<void, UpdateError> write_file_atomic(const std::filesystem::path& path,
                                                   std::string_view data) {
    std::error_code ec;
    if (path.has_parent_path() && !path.parent_path().empty()) {
        std::filesystem::create_directories(path.parent_path(), ec);
        if (ec) {
            return std::unexpected(UpdateError::IoError);
        }
    }
    const auto temp = path.string() + ".tmp";
    {
        std::ofstream output(temp, std::ios::binary | std::ios::trunc);
        if (!output) {
            return std::unexpected(UpdateError::IoError);
        }
        output.write(data.data(), static_cast<std::streamsize>(data.size()));
        output.flush();
        if (!output) {
            std::filesystem::remove(temp, ec);
            return std::unexpected(UpdateError::IoError);
        }
    }
    std::filesystem::rename(temp, path, ec);
    if (ec) {
        std::filesystem::remove(temp, ec);
        return std::unexpected(UpdateError::IoError);
    }
    return {};
}

}  // namespace fns::updater
