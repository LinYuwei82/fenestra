#include "fns/updater_back/state.h"

#include <charconv>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <system_error>
#include <utility>

#include "json.h"

namespace fns::updater_back {
namespace {

using json::Value;

std::expected<std::string, UpdateError> read_file(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return std::unexpected(UpdateError::IoError);
    }
    std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (in.bad()) {
        return std::unexpected(UpdateError::IoError);
    }
    return content;
}

std::expected<void, UpdateError> ensure_parent_directory(const std::filesystem::path& path) {
    const auto parent = path.parent_path();
    if (parent.empty()) {
        return {};
    }
    std::error_code ec;
    std::filesystem::create_directories(parent, ec);
    if (ec) {
        return std::unexpected(UpdateError::IoError);
    }
    return {};
}

}  // namespace

std::expected<UpdateState, UpdateError> load_state(const std::filesystem::path& path) {
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) {
        return UpdateState{};  // 文件不存在视为默认状态
    }

    auto content = read_file(path);
    if (!content) {
        return std::unexpected(content.error());
    }

    auto root = json::parse(*content);
    if (!root || root->type != Value::Type::Object) {
        return std::unexpected(UpdateError::InvalidManifest);
    }

    UpdateState state;
    if (const Value* seq = root->find("last_seq")) {
        if (seq->type != Value::Type::Number || seq->text.empty()) {
            return std::unexpected(UpdateError::InvalidManifest);
        }
        std::uint64_t value = 0;
        const auto [ptr, parse_ec] =
            std::from_chars(seq->text.data(), seq->text.data() + seq->text.size(), value);
        if (parse_ec != std::errc{} || ptr != seq->text.data() + seq->text.size()) {
            return std::unexpected(UpdateError::InvalidManifest);
        }
        state.last_seq = value;
    }
    if (const Value* version = root->find("last_version")) {
        if (version->type != Value::Type::String) {
            return std::unexpected(UpdateError::InvalidManifest);
        }
        state.last_version = version->text;
    }
    return state;
}

std::expected<void, UpdateError> save_state(const std::filesystem::path& path,
                                            const UpdateState& state) {
    std::string content = "{\"last_seq\":";
    content += std::to_string(state.last_seq);
    content += ",\"last_version\":";
    content += json::quote(state.last_version);
    content += "}\n";

    const auto bytes = std::span<const std::byte>(
        reinterpret_cast<const std::byte*>(content.data()), content.size());
    return write_file_atomic(path, bytes);
}

std::expected<void, UpdateError> write_file_atomic(const std::filesystem::path& path,
                                                   std::span<const std::byte> data) {
    auto parent = ensure_parent_directory(path);
    if (!parent) {
        return parent;
    }

    std::filesystem::path temp = path;
    temp += ".tmp";

    {
        std::ofstream out(temp, std::ios::binary | std::ios::trunc);
        if (!out) {
            return std::unexpected(UpdateError::IoError);
        }
        out.write(reinterpret_cast<const char*>(data.data()),
                  static_cast<std::streamsize>(data.size()));
        out.flush();
        if (!out) {
            out.close();
            std::error_code ignored;
            std::filesystem::remove(temp, ignored);
            return std::unexpected(UpdateError::IoError);
        }
    }

    std::error_code ec;
    std::filesystem::rename(temp, path, ec);
    if (ec) {
        std::error_code ignored;
        std::filesystem::remove(temp, ignored);
        return std::unexpected(UpdateError::IoError);
    }
    return {};
}

namespace {

// 默认文件 store：只是 load_state/save_state 的存取包装，不做任何判重。
class FileReleaseStateStore final : public ReleaseStateStore {
   public:
    explicit FileReleaseStateStore(std::filesystem::path path) : path_(std::move(path)) {}

    std::expected<ReleaseCursor, UpdateError> last_seen_seq(
        std::string_view /*product*/, ReleaseChannel /*channel*/) const override {
        auto state = load_state(path_);
        if (!state) {
            return std::unexpected(state.error());
        }
        return ReleaseCursor{state->last_seq, state->last_version};
    }

    std::expected<void, UpdateError> commit_seq(std::string_view /*product*/,
                                                ReleaseChannel /*channel*/,
                                                const ReleaseCursor& cursor) override {
        return save_state(path_, UpdateState{cursor.seq, cursor.version});
    }

   private:
    std::filesystem::path path_;
};

}  // namespace

std::shared_ptr<ReleaseStateStore> make_file_release_state_store(
    std::filesystem::path path) {
    return std::make_shared<FileReleaseStateStore>(std::move(path));
}

}  // namespace fns::updater_back
