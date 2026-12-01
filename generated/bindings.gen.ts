// 自动生成，请勿手改

export interface ReadFileArgs {
  path: string;
  binary?: boolean;
}

/** @capability app.greet */
export function greet(name: string): Promise<string>;
/** @capability fs.read */
export function readFile(args: ReadFileArgs): Promise<string>;
