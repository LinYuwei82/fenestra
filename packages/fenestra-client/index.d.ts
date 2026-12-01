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
  | "failed"
  | "cancelled"
  | "timed_out";

/** invoke 拒绝时携带的异常；AbortError / TimeoutError 也会带 code。 */
export interface FenestraError extends Error {
  code: FenestraErrorCode;
}

/** 宿主注入的原始客户端（由框架的 IPC 客户端脚本提供）。 */
export interface FnsBridge {
  invoke(method: string, payload?: unknown, options?: InvokeOptions): Promise<string>;
  onEvent(handler: EventHandler): void;
}

/**
 * 调用后端命令。
 * 后端返回文本时按 `T` 使用；结构化结果请传入对应的接口类型。
 * 失败时 reject 一个 `FenestraError`：cancelled -> AbortError，
 * timed_out -> TimeoutError，其余为带 code 的 Error。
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
}

export function client(): FenestraClient;

export default client;

declare global {
  interface Window {
    __fns?: FnsBridge;
  }
}
