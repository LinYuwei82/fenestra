#!/usr/bin/env python3
"""生成自动更新清单 payload，并按需调用 fns-sign 生成 Ed25519 签名信封。

清单字段与 updater 模块一致：
  schema / version / release_seq / url / sha256 / size / notes / channel

FNS_UPDATE_SIGNING_KEY 存在（128 位十六进制，seed||public_key）时，
对每个 payload 调用 fns-sign 生成 {"payload":..,"signature":..} 信封；
缺失时只输出 payload 并给出 warning，不视为失败。
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import subprocess
import sys
import tempfile
import urllib.parse
from pathlib import Path

# 诊断行含中文：Windows 控制台默认码页（如 en-US cp1252）编不出中文＝UnicodeEncodeError 直接退出 1，
# 发布链会误判为「清单生成失败」。stdout/stderr 一律按 UTF-8 输出，不可映射字符替换而非抛错。
for _stream in (sys.stdout, sys.stderr):
    if hasattr(_stream, "reconfigure"):
        _stream.reconfigure(encoding="utf-8", errors="replace")

# #10 WP-F 弃用提示（§7/§8）：fns release 编排调用会置 FNS_ORCHESTRATION=1 抑制本行，
# 只走 stderr＝stdout 的清单行判据（CI tee/CLI 回显）不受影响。
if not os.environ.get("FNS_ORCHESTRATION"):
    print(
        "[deprecated] scripts/gen_release_manifest.py 是旧发布入口，现仅作 fns release 的编排壳；"
        "单独使用请改用 'fns release --dir <项目根>'（docs/catchup-release-chain.md §7/§8）",
        file=sys.stderr,
    )

# 产物名 -> 清单平台名；顺序即匹配优先级。
PLATFORMS = (("windows", "windows"), ("macos", "macos"), ("linux", "linux"))
ARCHIVE_SUFFIXES = (".zip", ".tar.gz", ".tgz", ".appimage", ".dmg", ".pkg", ".exe")
VERSION_RE = re.compile(r"^\d+\.\d+\.\d+$")
KEY_RE = re.compile(r"^[0-9a-fA-F]{128}$")


def platform_of(name: str) -> str:
    lower = name.lower()
    for needle, platform in PLATFORMS:
        if needle in lower:
            return platform
    return ""


def sha256_and_size(path: Path) -> tuple[str, int]:
    digest = hashlib.sha256()
    size = 0
    with path.open("rb") as handle:
        while chunk := handle.read(1024 * 1024):
            digest.update(chunk)
            size += len(chunk)
    return digest.hexdigest(), size


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--assets", required=True, help="发布产物目录")
    parser.add_argument("--out-dir", required=True, help="清单输出目录")
    parser.add_argument("--version", required=True, help="major.minor.patch")
    parser.add_argument("--release-seq", required=True, type=int)
    parser.add_argument("--channel", required=True, choices=("stable", "beta"))
    parser.add_argument("--base-url", required=True, help="发布资产下载前缀，不含文件名")
    parser.add_argument("--notes", default="")
    parser.add_argument("--signer", default="", help="fns-sign 可执行文件路径")
    return parser.parse_args()


def sign_payload(signer: str, key_hex: str, payload: Path, envelope: Path) -> None:
    """把私钥写入临时文件后调用 fns-sign，避免密钥出现在命令行参数里。"""
    fd, key_path = tempfile.mkstemp(prefix="fns-release-key.", suffix=".hex")
    try:
        with os.fdopen(fd, "w", encoding="ascii") as handle:
            handle.write(key_hex)
        os.chmod(key_path, 0o600)
        subprocess.run(
            [signer, "sign", "--manifest", str(payload), "--key", key_path,
             "--out", str(envelope)],
            check=True,
        )
    finally:
        try:
            os.unlink(key_path)
        except OSError:
            pass


def main() -> int:
    args = parse_args()
    if not VERSION_RE.match(args.version):
        print(f"::error::version 必须是 major.minor.patch，实际为 {args.version!r}")
        return 2
    if args.release_seq <= 0:
        print("::error::release-seq 必须是正整数")
        return 2

    assets_dir = Path(args.assets)
    out_dir = Path(args.out_dir)
    if not assets_dir.is_dir():
        print(f"::error::资产目录不存在: {assets_dir}")
        return 2
    out_dir.mkdir(parents=True, exist_ok=True)

    key_hex = os.environ.get("FNS_UPDATE_SIGNING_KEY", "").strip()
    signer = args.signer
    can_sign = False
    if key_hex:
        if not KEY_RE.match(key_hex):
            print("::error::FNS_UPDATE_SIGNING_KEY 必须是 128 位十六进制（seed||public_key）")
            return 2
        if not signer or not Path(signer).is_file():
            print(f"::error::找不到签名工具: {signer or '<empty>'}")
            return 2
        can_sign = True
    else:
        print("::warning::FNS_UPDATE_SIGNING_KEY 未配置，只生成未签名 payload（客户端无法验签）")

    base_url = args.base_url.rstrip("/")
    candidates: dict[str, list[Path]] = {}
    for asset in sorted(assets_dir.iterdir()):
        if not asset.is_file() or not asset.name.lower().endswith(ARCHIVE_SUFFIXES):
            continue
        platform = platform_of(asset.name)
        if not platform:
            print(f"::warning::无法识别平台，跳过清单生成: {asset.name}")
            continue
        candidates.setdefault(platform, []).append(asset)

    # Windows 双形态并存（zip 便携包 + NSIS 安装包）时清单指向 NSIS .exe
    # （fenestra#20 口径：update_apply 走 make_nsis_strategy，zip 仅作手动下载产物）；
    # 其余平台同平台多产物仍视为冲突。
    detected: dict[str, Path] = {}
    for platform, assets in candidates.items():
        preferred = [a for a in assets if a.name.lower().endswith(".exe")] or assets
        if len(preferred) != 1:
            names = ", ".join(a.name for a in preferred)
            print(f"::error::平台 {platform} 出现多个产物: {names}")
            return 1
        detected[platform] = preferred[0]

    written: list[Path] = []
    for _, platform in PLATFORMS:
        asset = detected.get(platform)
        if asset is None:
            continue

        sha256_hex, size = sha256_and_size(asset)
        manifest = {
            "schema": 1,
            "version": args.version,
            "release_seq": args.release_seq,
            "url": f"{base_url}/{urllib.parse.quote(asset.name)}",
            "sha256": sha256_hex,
            "size": size,
            "notes": args.notes,
            "channel": args.channel,
        }
        payload = out_dir / f"manifest-{platform}.payload.json"
        payload.write_text(json.dumps(manifest, separators=(",", ":"), ensure_ascii=True) + "\n",
                           encoding="utf-8")
        written.append(payload)
        print(f"manifest[{platform}] asset={asset.name} sha256={sha256_hex} size={size}")

        if can_sign:
            envelope = out_dir / f"manifest-{platform}.json"
            sign_payload(signer, key_hex, payload, envelope)
            written.append(envelope)
            print(f"manifest[{platform}] signed -> {envelope.name}")

    if not detected:
        print("::error::未在资产目录中找到可发布产物")
        return 1
    if len(detected) != len(PLATFORMS):
        print(f"::warning::仅生成了 {sorted(detected)} 的清单，缺少部分平台产物")

    print(f"清单输出目录: {out_dir}（{len(written)} 个文件，签名: {'yes' if can_sign else 'no'}）")
    return 0


if __name__ == "__main__":
    sys.exit(main())
