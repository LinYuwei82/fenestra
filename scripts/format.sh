#!/usr/bin/env bash
# 按 CI quality 任务的同一范围检查/修复 C/C++ 格式。
# 本地优先使用 .venv-fmt 中与 CI 一致的 clang-format 21.1.8（安装见 README.zh-cn.md）。
set -euo pipefail

usage() {
    echo "用法: $0 --check|--fix" >&2
    exit 2
}

[ $# -eq 1 ] || usage
case "$1" in
    --check | --fix) mode=$1 ;;
    *) usage ;;
esac

repo_root=$(git rev-parse --show-toplevel)
cd "$repo_root"

files=()
while IFS= read -r file; do
    files+=("$file")
done < <(
    git ls-files |
        grep -E '^(include/fns/kernel/|include/fns/command_runtime\.h$|src/kernel/|src/platform/)' |
        grep -E '\.(h|hpp|c|cc|cpp)$' || true
)

if [ ${#files[@]} -eq 0 ]; then
    echo "format: 未找到受检文件"
    exit 0
fi

clang_format=${CLANG_FORMAT:-}
if [ -z "$clang_format" ] && [ -x "$repo_root/.venv-fmt/bin/clang-format" ]; then
    clang_format="$repo_root/.venv-fmt/bin/clang-format"
fi
clang_format=${clang_format:-clang-format}

if ! command -v "$clang_format" >/dev/null 2>&1; then
    echo "format: 找不到 ${clang_format}；CI 固定 21.1.8，安装方式见 README.zh-cn.md" >&2
    exit 1
fi

version=$("$clang_format" --version)
echo "format: $version"
case "$version" in
    *"version 21."*) ;;
    *) echo "format: 警告：CI 固定 clang-format 21.1.8，本机版本不同，结果可能不一致" >&2 ;;
esac

if [ "$mode" = "--check" ]; then
    "$clang_format" --dry-run --Werror "${files[@]}"
else
    "$clang_format" -i "${files[@]}"
fi
