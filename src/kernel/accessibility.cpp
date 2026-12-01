#include "fns/kernel/accessibility.h"

#include <string>
#include <string_view>

namespace fns::kernel {
namespace {

// JSON 字符串转义：只处理引号、反斜杠与控制字符，保持注入脚本可解析。
std::string quote(std::string_view text) {
    std::string out;
    out.reserve(text.size() + 2);
    out.push_back('"');
    static constexpr char kHex[] = "0123456789abcdef";
    for (const char raw : text) {
        const auto c = static_cast<unsigned char>(raw);
        switch (c) {
            case '"':
                out += "\\\"";
                break;
            case '\\':
                out += "\\\\";
                break;
            case '\n':
                out += "\\n";
                break;
            case '\r':
                out += "\\r";
                break;
            case '\t':
                out += "\\t";
                break;
            default:
                if (c < 0x20) {
                    out += "\\u00";
                    out.push_back(kHex[c >> 4]);
                    out.push_back(kHex[c & 0x0F]);
                } else {
                    out.push_back(raw);
                }
                break;
        }
    }
    out.push_back('"');
    return out;
}

std::string_view bool_literal(bool value) noexcept { return value ? "true" : "false"; }

}  // namespace

std::string_view accessible_role_name(AccessibleRole role) noexcept {
    switch (role) {
        case AccessibleRole::Window:
            return "window";
        case AccessibleRole::Dialog:
            return "dialog";
        case AccessibleRole::Alert:
            return "alert";
        case AccessibleRole::Application:
            return "application";
    }
    return "window";
}

std::string accessibility_preferences_json(const AccessibilityPreferences& preferences) {
    std::string json;
    json.reserve(96);
    json += "{\"supported\":";
    json += bool_literal(preferences.supported);
    json += ",\"screenReader\":";
    json += bool_literal(preferences.screen_reader);
    json += ",\"highContrast\":";
    json += bool_literal(preferences.high_contrast);
    json += ",\"reduceMotion\":";
    json += bool_literal(preferences.reduce_motion);
    json += '}';
    return json;
}

std::string accessible_name_script(std::string_view name) {
    std::string script;
    script.reserve(name.size() + 120);
    script +=
        "(function(n){var r=document.documentElement;if(r){r.setAttribute('aria-label',n);}})(";
    script += quote(name);
    script += ");";
    return script;
}

std::string tab_cycle_script(bool cycle) {
    // 捕获阶段拦截 Tab：首尾元素之间循环，中间仍交给引擎默认处理。
    // 关闭时移除监听器并清空句柄，恢复原生“Tab 到末尾绕出到宿主”的行为。
    if (!cycle) {
        return R"JS((function(){var k="__fnsTabCycle";)JS"
               R"JS(if(window[k]){document.removeEventListener("keydown",window[k],true);window[k]=null;}})();)JS";
    }
    return R"JS((function(){var k="__fnsTabCycle";)JS"
           R"JS(window[k]=function(e){)JS"
           R"JS(if(e.key!=="Tab"||e.altKey||e.ctrlKey||e.metaKey){return;})JS"
           R"JS(var n=document.querySelectorAll("a[href],area[href],button,input,select,textarea,)JS"
           R"JS(iframe,[tabindex]:not([tabindex='-1']),[contenteditable='true']");)JS"
           R"JS(var l=[];for(var i=0;i<n.length;i++){var el=n[i];)JS"
           R"JS(if(!el.disabled&&(el.offsetWidth||el.offsetHeight||el.getClientRects().length)){l.push(el);}})JS"
           R"JS(if(l.length===0){return;}var f=l[0],t=l[l.length-1];)JS"
           R"JS(if(e.shiftKey&&(document.activeElement===f||document.activeElement===document.body)){e.preventDefault();t.focus();})JS"
           R"JS(else if(!e.shiftKey&&document.activeElement===t){e.preventDefault();f.focus();}};)JS"
           R"JS(document.addEventListener("keydown",window[k],true);})();)JS";
}

std::string accessibility_bootstrap_script(const AccessibilityPreferences& preferences,
                                           std::string_view name, AccessibleRole role) {
    std::string payload;
    payload.reserve(name.size() + 160);
    payload += "{\"supported\":";
    payload += bool_literal(preferences.supported);
    payload += ",\"screenReader\":";
    payload += bool_literal(preferences.screen_reader);
    payload += ",\"highContrast\":";
    payload += bool_literal(preferences.high_contrast);
    payload += ",\"reduceMotion\":";
    payload += bool_literal(preferences.reduce_motion);
    payload += ",\"name\":";
    payload += quote(name);
    payload += ",\"role\":";
    payload += quote(accessible_role_name(role));
    payload += '}';

    std::string script;
    script.reserve(payload.size() + 320);
    script += "(function(p){window.__fnsAccessibility=Object.freeze(p);";
    script += "var r=document.documentElement;if(r){";
    script += "r.setAttribute('data-fns-high-contrast',p.highContrast?'true':'false');";
    script += "r.setAttribute('data-fns-reduce-motion',p.reduceMotion?'true':'false');";
    script += "r.setAttribute('data-fns-screen-reader',p.screenReader?'true':'false');}";
    script += "if(typeof window.dispatchEvent==='function'&&typeof CustomEvent!=='undefined'){";
    script += "window.dispatchEvent(new CustomEvent('fns:accessibility',{detail:p}));}})(";
    script += payload;
    script += ");";
    return script;
}

}  // namespace fns::kernel
