#include "fns/kernel/external_event.h"

#include <algorithm>
#include <cctype>
#include <utility>

namespace fns::kernel {

std::string normalize_extension(std::string_view extension) {
    // 去前导点（可打开清单比较空间不含点）。
    if (!extension.empty() && extension.front() == '.') {
        extension.remove_prefix(1);
    }
    std::string out;
    out.reserve(extension.size());
    for (const char c : extension) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    return out;
}

const char* external_event_kind_name(ExternalEventKind kind) noexcept {
    switch (kind) {
        case ExternalEventKind::DeepLink:
            return "deep_link";
        case ExternalEventKind::FileOpen:
            return "file_open";
        case ExternalEventKind::ArgvForward:
            return "argv_forward";
    }
    return "unknown";
}

std::size_t ExternalEventPending::offer(const ExternalEvent& event) {
    std::lock_guard<std::mutex> lock(mutex_);
    Bucket& bucket = buckets_[event.kind];
    if (bucket.drained) {
        return 0;
    }
    bucket.batches.push_back(event.payload);
    std::size_t dropped = 0;
    while (bucket.batches.size() > kExternalPendingCapPerKind) {
        bucket.batches.pop_front();
        ++dropped;
    }
    return dropped;
}

void ExternalEventPending::mark_drained(ExternalEventKind kind) {
    std::lock_guard<std::mutex> lock(mutex_);
    buckets_[kind].drained = true;
}

std::vector<ExternalEvent> ExternalEventPending::take(std::optional<ExternalEventKind> kind) {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<ExternalEvent> out;
    // 稳定序展开：nullopt 时按 DeepLink→FileOpen→ArgvForward。
    const ExternalEventKind order[] = {ExternalEventKind::DeepLink, ExternalEventKind::FileOpen,
                                       ExternalEventKind::ArgvForward};
    for (const ExternalEventKind k : order) {
        if (kind.has_value() && *kind != k) {
            continue;
        }
        auto found = buckets_.find(k);
        if (found == buckets_.end()) {
            continue;
        }
        for (std::vector<std::string>& batch : found->second.batches) {
            out.push_back(ExternalEvent{k, std::move(batch), ExternalEventSource::StartupArgs});
        }
        found->second.batches.clear();
        found->second.drained = true;
    }
    return out;
}

bool ExternalEventPending::is_drained(ExternalEventKind kind) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto found = buckets_.find(kind);
    return found != buckets_.end() && found->second.drained;
}

}  // namespace fns::kernel
