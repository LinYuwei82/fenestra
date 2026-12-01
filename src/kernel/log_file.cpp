#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <string>
#include <system_error>

#include "fns/kernel/log.h"

namespace fns::kernel {
namespace {

struct RollingState {
    std::mutex mutex;
    std::filesystem::path path;
    std::size_t max_bytes = 1;
    std::size_t max_files = 0;
    std::size_t size = 0;
    std::ofstream stream;
};

std::filesystem::path rotated_path(const std::filesystem::path& base, std::size_t index) {
    return std::filesystem::path(base.string() + "." + std::to_string(index));
}

bool open_stream(RollingState& state, bool truncate) {
    const auto mode = std::ios::binary | (truncate ? std::ios::trunc : std::ios::app);
    state.stream.open(state.path, mode);
    if (!state.stream) {
        return false;
    }
    if (truncate) {
        state.size = 0;
        return true;
    }
    std::error_code code;
    const auto size = std::filesystem::file_size(state.path, code);
    state.size = code ? 0 : static_cast<std::size_t>(size);
    return true;
}

void rotate(RollingState& state) {
    state.stream.close();
    std::error_code code;
    if (state.max_files == 0) {
        open_stream(state, true);
        return;
    }
    std::filesystem::remove(rotated_path(state.path, state.max_files), code);
    for (std::size_t index = state.max_files; index > 1; --index) {
        const auto from = rotated_path(state.path, index - 1);
        if (std::filesystem::exists(from, code)) {
            std::filesystem::rename(from, rotated_path(state.path, index), code);
        }
    }
    std::filesystem::rename(state.path, rotated_path(state.path, 1), code);
    open_stream(state, true);
}

}  // namespace

bool install_file_log_sink(const std::filesystem::path& path, std::size_t max_bytes,
                           std::size_t max_files) {
    auto state = std::make_shared<RollingState>();
    state->path = path;
    state->max_bytes = std::max<std::size_t>(max_bytes, 1);
    state->max_files = max_files;

    std::error_code code;
    if (!path.parent_path().empty()) {
        std::filesystem::create_directories(path.parent_path(), code);
        if (code) {
            return false;
        }
    }
    if (!open_stream(*state, false)) {
        return false;
    }

    set_log_sink([state](const LogRecord& record) {
        const std::string line = format_log_record(record);
        const std::lock_guard<std::mutex> lock(state->mutex);
        if (state->size > 0 && state->size + line.size() > state->max_bytes) {
            rotate(*state);
        }
        state->stream.write(line.data(), static_cast<std::streamsize>(line.size()));
        state->stream.flush();
        state->size += line.size();
    });
    return true;
}

}  // namespace fns::kernel
