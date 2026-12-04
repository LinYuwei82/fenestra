#pragma once

#include <string_view>

namespace fns::frontend {

// 前端 IPC 客户端：把二进制帧以 Base64 文本经 WebView 消息通道收发。
// 暴露 window.__fns.invoke(method, payload) 与 window.__fns.onEvent(handler)；
// onEvent 除内核/插件事件外，也会收到诊断事件 navigation.intercepted /
// csp.violated / asset.miss（payload 为 {"url","reason","hint"?} JSON，
// 是否展示由应用层决定）。
// 帧格式与 include/fns/ipc/frame.h 保持一致（小端、20 字节定长头）。
inline constexpr std::string_view kIpcClientJs = R"JS((function () {
  "use strict";
  var ALPHABET = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

  function toBase64(bytes) {
    var out = "";
    for (var i = 0; i < bytes.length; i += 3) {
      var b0 = bytes[i];
      var b1 = i + 1 < bytes.length ? bytes[i + 1] : 0;
      var b2 = i + 2 < bytes.length ? bytes[i + 2] : 0;
      out += ALPHABET[b0 >> 2];
      out += ALPHABET[((b0 & 3) << 4) | (b1 >> 4)];
      out += i + 1 < bytes.length ? ALPHABET[((b1 & 15) << 2) | (b2 >> 6)] : "=";
      out += i + 2 < bytes.length ? ALPHABET[b2 & 63] : "=";
    }
    return out;
  }

  function fromBase64(text) {
    var clean = text.replace(/=+$/, "");
    var out = new Uint8Array((clean.length * 3) >> 2);
    var acc = 0;
    var bits = 0;
    var pos = 0;
    for (var i = 0; i < clean.length; i++) {
      var value = ALPHABET.indexOf(clean.charAt(i));
      if (value < 0) {
        throw new Error("bad base64");
      }
      acc = (acc << 6) | value;
      bits += 6;
      if (bits >= 8) {
        bits -= 8;
        out[pos++] = (acc >> bits) & 255;
      }
    }
    return out;
  }

  function utf8Encode(text) {
    if (typeof TextEncoder !== "undefined") {
      return new TextEncoder().encode(text);
    }
    var bytes = [];
    for (var i = 0; i < text.length; i++) {
      var code = text.charCodeAt(i);
      if (code < 0x80) {
        bytes.push(code);
      } else if (code < 0x800) {
        bytes.push(0xc0 | (code >> 6), 0x80 | (code & 63));
      } else {
        bytes.push(0xe0 | (code >> 12), 0x80 | ((code >> 6) & 63), 0x80 | (code & 63));
      }
    }
    return new Uint8Array(bytes);
  }

  function utf8Decode(bytes) {
    if (typeof TextDecoder !== "undefined") {
      return new TextDecoder().decode(bytes);
    }
    var out = "";
    for (var i = 0; i < bytes.length; i++) {
      out += String.fromCharCode(bytes[i]);
    }
    return out;
  }

  function buildFrame(type, id, method, payload) {
    var methodBytes = utf8Encode(method);
    var payloadBytes = utf8Encode(payload);
    var buffer = new Uint8Array(20 + methodBytes.length + payloadBytes.length);
    var view = new DataView(buffer.buffer);
    view.setUint32(0, 0x31534e46, true);
    buffer[4] = 1;
    buffer[5] = type;
    view.setUint16(6, 0, true);
    view.setUint32(8, id, true);
    view.setUint32(12, methodBytes.length, true);
    view.setUint32(16, payloadBytes.length, true);
    buffer.set(methodBytes, 20);
    buffer.set(payloadBytes, 20 + methodBytes.length);
    return buffer;
  }

  function parseFrame(bytes) {
    if (bytes.length < 20) {
      return null;
    }
    var view = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
    if (view.getUint32(0, true) !== 0x31534e46) {
      return null;
    }
    var methodLength = view.getUint32(12, true);
    var payloadLength = view.getUint32(16, true);
    if (20 + methodLength + payloadLength > bytes.length) {
      return null;
    }
    return {
      type: bytes[5],
      id: view.getUint32(8, true),
      method: utf8Decode(bytes.subarray(20, 20 + methodLength)),
      payload: utf8Decode(bytes.subarray(20 + methodLength, 20 + methodLength + payloadLength))
    };
  }

  var nextId = 1;
  var pending = new Map();
  var listeners = [];

  function namedError(name, message, code) {
    var error;
    if (typeof DOMException !== "undefined") {
      error = new DOMException(message, name);
    } else {
      error = new Error(message);
      error.name = name;
    }
    if (code) {
      // DOMException 的 code 是原型上的只读访问器，必须定义自有属性覆盖。
      Object.defineProperty(error, "code", { value: code, writable: true, configurable: true });
    }
    return error;
  }

  function abortError() {
    return namedError("AbortError", "The operation was aborted.", "cancelled");
  }

  // C++ 侧错误码到前端异常：错误对象统一带 code 属性。
  // cancelled -> AbortError，timed_out -> TimeoutError，其余（invalid_argument /
  // not_found / forbidden / not_supported / wrong_thread / conflict / failed /
  // bad_request）保持 Error。
  // Error 帧 payload 统一为 {"code":"...","detail":"..."} 错误信封；
  // 兼容窗口期仍解析旧格式裸字符串，code 读取不受影响。
  function errorFor(payload) {
    var code = payload;
    var detail = null;
    if (typeof payload === "string" && payload.charAt(0) === "{") {
      try {
        var parsed = JSON.parse(payload);
        if (parsed && typeof parsed.code === "string") {
          code = parsed.code;
          detail = typeof parsed.detail === "string" ? parsed.detail : null;
        }
      } catch (e) {
        // 非法 JSON：按原始文本处理。
      }
    }
    if (code === "cancelled") {
      return abortError();
    }
    if (code === "timed_out") {
      return namedError("TimeoutError", detail || "The command timed out.", code);
    }
    var error = new Error(detail || code);
    error.code = code;
    return error;
  }

  function dispatch(raw) {
    if (typeof raw !== "string") {
      return;
    }
    var frame;
    try {
      frame = parseFrame(fromBase64(raw));
    } catch (error) {
      return;
    }
    if (!frame) {
      return;
    }
    if (frame.type === 2 || frame.type === 4) {
      var entry = pending.get(frame.id);
      if (!entry) {
        return;
      }
      pending.delete(frame.id);
      if (frame.type === 2) {
        entry.resolve(frame.payload);
      } else {
        entry.reject(errorFor(frame.payload));
      }
      return;
    }
    if (frame.type === 3) {
      for (var i = 0; i < listeners.length; i++) {
        listeners[i](frame.method, frame.payload);
      }
    }
  }

  // 传输适配：WebView2 用 chrome.webview；WKWebView / WebKitGTK 用 messageHandlers.fns。
  function nativePost(text) {
    if (window.chrome && window.chrome.webview) {
      window.chrome.webview.postMessage(text);
      return;
    }
    if (window.webkit && window.webkit.messageHandlers && window.webkit.messageHandlers.fns) {
      window.webkit.messageHandlers.fns.postMessage(text);
    }
  }

  var api = {
    // invoke(method, payload, { signal })：Promise 支持 AbortSignal；
    // 中止时发送 Cancel 帧（type 5），C++ 侧标记结果丢弃。
    invoke: function (method, payload, options) {
      var opts = options || {};
      var signal = opts.signal;
      if (signal && signal.aborted) {
        return Promise.reject(abortError());
      }
      var id = nextId++;
      var body = typeof payload === "string" ? payload : JSON.stringify(payload === undefined ? null : payload);
      return new Promise(function (resolve, reject) {
        var onAbort = function () {
          if (!pending.has(id)) {
            return;
          }
          pending.delete(id);
          nativePost(toBase64(buildFrame(5, id, method, "")));
          reject(abortError());
        };
        var settle = function (fn) {
          return function (value) {
            if (signal && signal.removeEventListener) {
              signal.removeEventListener("abort", onAbort);
            }
            fn(value);
          };
        };
        pending.set(id, { resolve: settle(resolve), reject: settle(reject) });
        if (signal && signal.addEventListener) {
          signal.addEventListener("abort", onAbort, { once: true });
        }
        nativePost(toBase64(buildFrame(1, id, method, body)));
      });
    },
    onEvent: function (handler) {
      listeners.push(handler);
    },
    // 原生侧（WKWebView / WebKitGTK）通过该入口注入下行文本。
    _receive: dispatch
  };
  window.__fns = api;

  if (window.chrome && window.chrome.webview) {
    window.chrome.webview.addEventListener("message", function (event) {
      dispatch(event.data);
    });
  }
})();)JS";

}  // namespace fns::frontend
