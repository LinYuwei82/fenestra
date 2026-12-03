// 自动生成，请勿手改

import { invoke } from "@fenestra-js/client";

export interface DemoStatus {
  name: string;
  ready: boolean;
  uptime_ms: string;
  ports: number[];
  last_error: string | null;
}

/** @capability app.greet */
export function greet(name: string, signal?: AbortSignal): Promise<string> {
  return invoke<string>("greet", { name: name }, { signal });
}

/** @capability app.add */
export function add(a: number, b: number, signal?: AbortSignal): Promise<number> {
  return invoke<string>("add", { a: a, b: b }, { signal }).then((text) => JSON.parse(text) as number);
}

/** @capability app.uptime */
export function uptime(signal?: AbortSignal): Promise<string> {
  return invoke<string>("uptime", undefined, { signal }).then((text) => JSON.parse(text) as string);
}

/** @capability app.status */
export function status(signal?: AbortSignal): Promise<DemoStatus> {
  return invoke<string>("status", undefined, { signal }).then((text) => JSON.parse(text) as DemoStatus);
}

