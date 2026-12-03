// 自动生成，请勿手改

import { invoke } from "@fenestra-js/client";

export interface ReadFileArgs {
  path: string;
  binary?: boolean;
}

/** @capability app.greet */
export function greet(name: string, signal?: AbortSignal): Promise<string> {
  return invoke<string>("greet", { name: name }, { signal });
}

/** @capability fs.read */
export function readFile(args: ReadFileArgs, signal?: AbortSignal): Promise<string> {
  return invoke<string>("read_file", { args: args }, { signal });
}

