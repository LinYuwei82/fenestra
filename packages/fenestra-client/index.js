/**
 * Fenestra 前端 IPC 薄封装。
 *
 * 只包装宿主注入的 window.__fns，不包含 WASM 或原生绑定；
 * 取消、超时与帧协议均由内核与内置客户端脚本负责。
 */

function bridge() {
  const api = typeof window !== "undefined" ? window.__fns : undefined;
  if (!api || typeof api.invoke !== "function") {
    throw new Error("[fenestra] window.__fns 未注入：请先加载框架的 IPC 客户端脚本");
  }
  return api;
}

/**
 * 调用后端命令。
 * @param {string} method 命令名（与 CommandDescriptor::name 一致）
 * @param {unknown} [payload] JSON 值或已序列化文本
 * @param {{ signal?: AbortSignal }} [options] signal 中止时发送 Cancel 帧
 * @returns {Promise<string>} 原始响应文本，不会自动 JSON.parse；
 * 数字、布尔和结构化 JSON 需要调用方自行转换。
 * `fns gen bindings` 生成的绑定已对非 string 返回值自动 JSON.parse，
 * 绕过绑定直接用本函数时仍需自行转换。
 */
export function invoke(method, payload, options) {
  return bridge().invoke(method, payload, options);
}

const listeners = new Set();
let subscribed = false;

/**
 * 订阅内核事件；返回取消订阅函数。
 * @param {(topic: string, payload: string) => void} handler
 * @returns {() => void}
 */
export function onEvent(handler) {
  if (typeof handler !== "function") {
    throw new TypeError("[fenestra] onEvent(handler) 需要函数");
  }
  if (!subscribed) {
    bridge().onEvent((topic, payload) => {
      for (const listener of Array.from(listeners)) {
        listener(topic, payload);
      }
    });
    subscribed = true;
  }
  listeners.add(handler);
  return () => {
    listeners.delete(handler);
  };
}

/** 返回同一套调用的对象形态，便于依赖注入。 */
export function client() {
  return { invoke, onEvent, messageBox, confirm, ask };
}

export default { invoke, onEvent, client, messageBox, confirm, ask };

// ---------- 对话框（WebView 内 HTML 实现，无原生依赖） ----------

const DIALOG_STYLE_ID = "fns-dialog-style";

const DIALOG_CSS = `
.fns-dialog-backdrop{position:fixed;inset:0;background:rgba(0,0,0,.45);display:flex;
  align-items:center;justify-content:center;z-index:2147483646;font-family:system-ui,sans-serif}
.fns-dialog{background:var(--fns-dialog-bg,#fff);color:var(--fns-dialog-fg,#1a1a1a);
  border-radius:10px;max-width:26rem;width:calc(100vw - 3rem);padding:1.1rem 1.2rem;
  box-shadow:0 8px 30px rgba(0,0,0,.35)}
.fns-dialog-title{font-size:1rem;font-weight:600;margin:0 0 .5rem}
.fns-dialog-message{font-size:.9rem;line-height:1.5;margin:0 0 .9rem;white-space:pre-wrap;word-break:break-word}
.fns-dialog-input{width:100%;box-sizing:border-box;font:inherit;font-size:.9rem;
  padding:.45rem .6rem;margin-bottom:.9rem;border:1px solid var(--fns-dialog-border,#c9c9c9);
  border-radius:6px;background:var(--fns-dialog-field,#fff);color:inherit}
.fns-dialog-actions{display:flex;justify-content:flex-end;gap:.5rem}
.fns-dialog-btn{font:inherit;font-size:.9rem;padding:.4rem 1rem;border-radius:6px;cursor:pointer;
  border:1px solid var(--fns-dialog-border,#c9c9c9);background:transparent;color:inherit}
.fns-dialog-btn--ok{background:var(--fns-dialog-accent,#4f6ef7);border-color:var(--fns-dialog-accent,#4f6ef7);color:#fff}
@media (prefers-color-scheme:dark){.fns-dialog{--fns-dialog-bg:#252528;--fns-dialog-fg:#e8e8ea;
  --fns-dialog-border:#4a4a4f;--fns-dialog-field:#1d1d20}}
`;

function ensure_style() {
  if (typeof document === "undefined") {
    throw new Error("[fenestra] 对话框需要 DOM 环境（WebView 页面内使用）");
  }
  if (!document.getElementById(DIALOG_STYLE_ID)) {
    const style = document.createElement("style");
    style.id = DIALOG_STYLE_ID;
    style.textContent = DIALOG_CSS;
    document.head.appendChild(style);
  }
}

/** 对话框按钮文案与输入默认值；文案均按纯文本渲染。 */
function build_dialog({ title, message, ok_text, cancel_text, default_value }) {
  ensure_style();
  return new Promise((resolve) => {
    const backdrop = document.createElement("div");
    backdrop.className = "fns-dialog-backdrop";
    const box = document.createElement("div");
    box.className = "fns-dialog";
    box.setAttribute("role", "dialog");
    box.setAttribute("aria-modal", "true");

    if (title) {
      const heading = document.createElement("p");
      heading.className = "fns-dialog-title";
      heading.textContent = title;
      box.appendChild(heading);
    }
    const body = document.createElement("p");
    body.className = "fns-dialog-message";
    body.textContent = message ?? "";
    box.appendChild(body);

    let input = null;
    if (default_value !== undefined) {
      input = document.createElement("input");
      input.className = "fns-dialog-input";
      input.value = default_value;
      input.setAttribute("aria-label", "输入");
      box.appendChild(input);
    }

    const actions = document.createElement("div");
    actions.className = "fns-dialog-actions";
    const finish = (value) => {
      backdrop.remove();
      document.removeEventListener("keydown", on_key, true);
      resolve(value);
    };
    const ok_btn = document.createElement("button");
    ok_btn.className = "fns-dialog-btn fns-dialog-btn--ok";
    ok_btn.textContent = ok_text ?? "确定";
    ok_btn.addEventListener("click", () =>
      finish(input ? input.value : "ok")
    );
    actions.appendChild(ok_btn);
    if (cancel_text !== null) {
      const cancel_btn = document.createElement("button");
      cancel_btn.className = "fns-dialog-btn";
      cancel_btn.textContent = cancel_text ?? "取消";
      cancel_btn.addEventListener("click", () => finish(null));
      actions.appendChild(cancel_btn);
    }
    box.appendChild(actions);
    backdrop.appendChild(box);
    document.body.appendChild(backdrop);

    const on_key = (event) => {
      if (event.key === "Escape") {
        event.stopPropagation();
        finish(null);
      } else if (event.key === "Enter" && (!input || event.target === input)) {
        event.stopPropagation();
        finish(input ? input.value : "ok");
      }
    };
    document.addEventListener("keydown", on_key, true);
    (input ?? ok_btn).focus();
  });
}

/**
 * 消息提示：单个确定按钮，resolve "ok"。
 * @param {{ title?: string, message: string, okText?: string }} options
 * @returns {Promise<"ok">}
 */
export function messageBox(options) {
  return build_dialog({
    title: options?.title,
    message: options?.message,
    ok_text: options?.okText,
    cancel_text: null,
  });
}

/**
 * 确认框：确定 / 取消，resolve true 或 false。
 * @param {{ title?: string, message: string, okText?: string, cancelText?: string }} options
 * @returns {Promise<boolean>}
 */
export function confirm(options) {
  return build_dialog({
    title: options?.title,
    message: options?.message,
    ok_text: options?.okText,
    cancel_text: options?.cancelText,
  }).then((value) => value === "ok");
}

/**
 * 输入框：确定返回输入文本（可为空串），取消 resolve null。
 * @param {{ title?: string, message?: string, defaultValue?: string, okText?: string, cancelText?: string }} options
 * @returns {Promise<string | null>}
 */
export function ask(options) {
  return build_dialog({
    title: options?.title,
    message: options?.message ?? "",
    ok_text: options?.okText,
    cancel_text: options?.cancelText,
    default_value: options?.defaultValue ?? "",
  });
}
