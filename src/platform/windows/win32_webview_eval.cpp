#include "win32_webview.h"

#include <charconv>
#include <cstdint>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

#include "win32_util.h"

namespace fns::kernel::detail {

bool Win32WebView::eval_with_result(std::string_view script, EvalCallback callback) {
    if (webview_ == nullptr || !callback) {
        return false;
    }
    const std::uint64_t id = next_eval_id_++;
    eval_waiters_[id] = std::move(callback);
    const std::wstring wide = win32_detail::utf8_to_utf16(build_eval_script(script, id));
    if (FAILED(webview_->ExecuteScript(wide.c_str(), nullptr))) {
        eval_waiters_.erase(id);
        return false;
    }
    return true;
}

std::string Win32WebView::build_eval_script(std::string_view script, std::uint64_t id) {
    const std::string request = std::to_string(id);
    std::string out;
    out.reserve(script.size() + 512);
    out += "(function(){function J(v){try{var s=JSON.stringify(v===undefined?null:v);";
    out += "return s===undefined?'null':s}catch(e){return 'null'}}try{var v=(";
    out.append(script);
    out += ");if(v&&typeof v.then==='function'){v.then(function(r){";
    out += "window.chrome.webview.postMessage('fnsEval:" + request + ":ok:'+J(r))},";
    out += "function(e){window.chrome.webview.postMessage('fnsEval:" + request +
           ":err:'+String(e))})}else{";
    out += "window.chrome.webview.postMessage('fnsEval:" + request + ":ok:'+J(v))}}";
    out += "catch(e){window.chrome.webview.postMessage('fnsEval:" + request +
           ":err:'+String(e))}})();";
    return out;
}

bool Win32WebView::handle_eval_message(std::string_view text) {
    static constexpr std::string_view kPrefix = "fnsEval:";
    if (!text.starts_with(kPrefix)) {
        return false;
    }
    std::string_view rest = text.substr(kPrefix.size());
    const std::size_t id_end = rest.find(':');
    if (id_end == std::string_view::npos) {
        return true;
    }
    const std::string_view id_text = rest.substr(0, id_end);
    rest.remove_prefix(id_end + 1);
    const std::size_t status_end = rest.find(':');
    if (status_end == std::string_view::npos) {
        return true;
    }
    const std::string_view status = rest.substr(0, status_end);
    const std::string_view payload = rest.substr(status_end + 1);

    std::uint64_t id = 0;
    const auto parsed = std::from_chars(id_text.data(), id_text.data() + id_text.size(), id);
    if (parsed.ec != std::errc{} || parsed.ptr != id_text.data() + id_text.size()) {
        return true;
    }
    auto waiter = eval_waiters_.find(id);
    if (waiter == eval_waiters_.end()) {
        return true;
    }
    EvalResult result;
    if (status == "ok") {
        result.ok = true;
        result.value = std::string(payload);
    } else {
        result.ok = false;
        result.error = std::string(payload);
    }
    EvalCallback callback = std::move(waiter->second);
    eval_waiters_.erase(waiter);
    if (callback) {
        callback(result);
    }
    return true;
}

}  // namespace fns::kernel::detail
