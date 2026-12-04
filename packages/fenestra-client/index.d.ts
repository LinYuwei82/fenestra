// Fenestra 前端 IPC 类型声明：纯类型，无运行时实现。

export interface InvokeOptions {
  /** 中止信号；中止时发送 Cancel 帧，Promise 以 AbortError 拒绝。 */
  signal?: AbortSignal;
}

export type EventHandler = (topic: string, payload: string) => void;

/** 内核回传的标准错误码。 */
export type FenestraErrorCode =
  | "bad_request"
  | "invalid_argument"
  | "not_found"
  | "forbidden"
  | "not_supported"
  | "wrong_thread"
  | "conflict"
  | "failed"
  | "cancelled"
  | "timed_out";

/** invoke 拒绝时携带的异常；AbortError / TimeoutError 也会带 code。 */
export interface FenestraError extends Error {
  code: FenestraErrorCode;
}

/** 宿主注入的原始客户端（由框架的 IPC 客户端脚本提供）。 */
export interface FnsBridge {
  /** 成功时 resolve 原始响应文本；不会自动 JSON.parse。 */
  invoke(method: string, payload?: unknown, options?: InvokeOptions): Promise<string>;
  onEvent(handler: EventHandler): void;
}

/**
 * 调用后端命令。
 *
 * @typeParam T 仅为调用方声明的返回类型，不会在运行时校验或转换。
 * 原生客户端始终 resolve 原始响应文本，不会统一规范化 C++ 返回编码：
 * 生成绑定的普通字符串已去掉 JSON 引号；number / boolean / 对象 / 数组
 * 仍是 JSON 文本，需要显式 Number、JSON.parse 等转换后才能按 T 使用。
 * `fns gen bindings` 生成的绑定已对非 string 返回值自动 JSON.parse，
 * 绕过绑定直接用本函数时仍需自行转换。
 * 直接注册的原生命令则原样返回 handler 给出的字符串。
 *
 * 失败时 reject 一个 `FenestraError`：cancelled -> AbortError，
 * timed_out -> TimeoutError，其余为带 code 的 Error；
 * 错误信封的 detail 非空时用作 Error.message。
 */
export function invoke<T = string>(
  method: string,
  payload?: unknown,
  options?: InvokeOptions
): Promise<T>;

/** 订阅内核事件，返回取消订阅函数。 */
export function onEvent(handler: EventHandler): () => void;

export interface FenestraClient {
  invoke: typeof invoke;
  onEvent: typeof onEvent;
  messageBox: typeof messageBox;
  confirm: typeof confirm;
  ask: typeof ask;
}

export function client(): FenestraClient;

export default client;

// ---------- 对话框（WebView 内 HTML 实现） ----------

export interface MessageBoxOptions {
  /** 标题；缺省时不渲染标题行。 */
  title?: string;
  /** 正文（纯文本渲染，支持换行）。 */
  message: string;
  /** 确定按钮文案，默认「确定」。 */
  okText?: string;
}

export interface ConfirmOptions extends MessageBoxOptions {
  /** 取消按钮文案，默认「取消」。 */
  cancelText?: string;
}

export interface AskOptions extends ConfirmOptions {
  /** 输入框默认值。 */
  defaultValue?: string;
}

/** 消息提示：单个确定按钮，resolve "ok"。 */
export function messageBox(options: MessageBoxOptions): Promise<"ok">;

/** 确认框：resolve true（确定）或 false（取消 / Escape）。 */
export function confirm(options: ConfirmOptions): Promise<boolean>;

/** 输入框：resolve 输入文本（可为空串）或 null（取消 / Escape）。 */
export function ask(options: AskOptions): Promise<string | null>;

declare global {
  interface Window {
    __fns?: FnsBridge;
  }
}
