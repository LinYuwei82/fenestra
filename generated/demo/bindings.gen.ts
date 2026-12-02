// 自动生成，请勿手改

import { invoke } from "@fenestra-js/client";

/** @capability app.greet */
export function greet(name: string): Promise<string> {
  return invoke<string>("greet", { name: name });
}

/** @capability app.add */
export function add(a: number, b: number): Promise<number> {
  return invoke<number>("add", { a: a, b: b });
}

