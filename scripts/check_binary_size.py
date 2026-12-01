#!/usr/bin/env python3
"""性能预算：检查可执行文件体积是否超过上限。"""

import os
import sys

DEFAULT_LIMIT = 3 * 1024 * 1024


def main() -> int:
    if len(sys.argv) < 2:
        print("usage: check_binary_size.py <binary> [limit_bytes]")
        return 2

    path = sys.argv[1]
    limit = int(sys.argv[2]) if len(sys.argv) > 2 else DEFAULT_LIMIT
    if not os.path.isfile(path):
        print(f"missing binary: {path}")
        return 2

    size = os.path.getsize(path)
    print(f"{path}: {size} bytes (limit {limit})")
    if size > limit:
        print("FAIL: binary exceeds size budget")
        return 1
    print("OK: binary within size budget")
    return 0


if __name__ == "__main__":
    sys.exit(main())
