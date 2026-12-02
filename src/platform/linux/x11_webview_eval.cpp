#include "x11_webview.h"

#include <string>
#include <string_view>
#include <utility>

namespace fns::kernel::detail {

bool GtkWebView::eval_with_result(std::string_view script, EvalCallback callback) {
    if (web_ == nullptr || !callback) {
        return false;
    }
    auto* holder = new EvalCallback(std::move(callback));
#ifdef FNS_HAVE_WEBKIT_ASYNC_JS
    // 函数体按 async 语义执行，会等待 Promise 兑现。
    const std::string body = "return await (" + std::string(script) + ");";
    webkit_web_view_call_async_javascript_function(WEBKIT_WEB_VIEW(web_), body.c_str(),
                                                   static_cast<gssize>(body.size()), nullptr,
                                                   nullptr, nullptr, on_eval_async, holder);
    return true;
#else
    // 老版本只有同步求值：Promise 会作为对象返回，不会等待。
    const std::string source(script);
    webkit_web_view_evaluate_javascript(WEBKIT_WEB_VIEW(web_), source.c_str(),
                                        static_cast<gssize>(source.size()), nullptr, nullptr,
                                        nullptr, on_eval_sync, holder);
    return true;
#endif
}

EvalResult GtkWebView::make_eval_result(JSCValue* value, GError* error) {
    EvalResult result;
    if (error != nullptr) {
        result.ok = false;
        result.error = error->message != nullptr ? error->message : "eval_failed";
        g_error_free(error);
        return result;
    }
    result.ok = true;
    if (value == nullptr) {
        result.value = "null";
        return result;
    }
    gchar* json = jsc_value_to_json(value, 0);
    result.value = json != nullptr ? json : "null";
    g_free(json);
    g_object_unref(value);
    return result;
}

#ifdef FNS_HAVE_WEBKIT_ASYNC_JS
void GtkWebView::on_eval_async(GObject* object, GAsyncResult* result, gpointer user_data) {
    auto* callback = static_cast<EvalCallback*>(user_data);
    GError* error = nullptr;
    JSCValue* value = webkit_web_view_call_async_javascript_function_finish(WEBKIT_WEB_VIEW(object),
                                                                            result, &error);
    EvalResult evaluated = make_eval_result(value, error);
    if (callback != nullptr) {
        if (*callback) {
            (*callback)(evaluated);
        }
        delete callback;
    }
}
#endif

void GtkWebView::on_eval_sync(GObject* object, GAsyncResult* result, gpointer user_data) {
    auto* callback = static_cast<EvalCallback*>(user_data);
    GError* error = nullptr;
    JSCValue* value =
        webkit_web_view_evaluate_javascript_finish(WEBKIT_WEB_VIEW(object), result, &error);
    EvalResult evaluated = make_eval_result(value, error);
    if (callback != nullptr) {
        if (*callback) {
            (*callback)(evaluated);
        }
        delete callback;
    }
}

}  // namespace fns::kernel::detail
