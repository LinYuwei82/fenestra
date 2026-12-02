// 自动生成，请勿手改

import { invoke } from "@fenestra-js/client";

export interface ReadFileArgs {
  path: string;
  binary?: boolean;
}

/** @capability app.greet */
export function greet(name: string): Promise<string> {
  return invoke<string>("greet", { name: name });
}

/** @capability fs.read */
export function readFile(args: ReadFileArgs): Promise<string> {
  return invoke<string>("read_file", { args: args });
}

