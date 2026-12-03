// 自动生成，请勿手改

import { invoke } from "@fenestra-js/client";

/** @capability app.greet */
export function greet(name: string, signal?: AbortSignal): Promise<string> {
  return invoke<string>("greet", { name: name }, { signal });
}

/** @capability app.add */
export function add(a: number, b: number, signal?: AbortSignal): Promise<number> {
  return invoke<number>("add", { a: a, b: b }, { signal });
}

