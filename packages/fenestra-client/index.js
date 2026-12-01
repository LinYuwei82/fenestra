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
 * @returns {Promise<unknown>}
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
  return { invoke, onEvent };
}

export default { invoke, onEvent, client };
