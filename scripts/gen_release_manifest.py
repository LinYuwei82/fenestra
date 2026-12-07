#!/usr/bin/env python3
"""生成 v2 自动更新清单 payload，并按需调用 fns-sign 产出 Ed25519 签名信封。

清单形态以 updater/include/fns/updater/manifest.h 为唯一真源：
  身份格：schema=2 / format="fns-v2" / product（缺省＝通用清单）
  正文格：version / release_seq / channel / releaseNotes / files[]
  files[] 每格：url / sha512（64 字节摘要的 base64）/ size / platform / arch

本脚本只出 schema 2，不含任何 v1 清单分支：旧形态清单由客户端按 UnsupportedSchema
明确拒绝，因此发布链不可能「静默发出一份没人认领的清单」。

产出**一份**覆盖全平台的清单（v2 的 files[] 天生多产物），文件名 manifest-feed.payload.json
＋ manifest-feed.json——沿用 CLI 侧 manifest-*.payload.json ↔ manifest-*.json 命名约定。
files[] 顺序即客户端选择顺序：select_artifact 取第一个匹配 platform＋arch 的条目，故同平台
把可安装形态排在压缩包之前（Windows 的 NSIS .exe 先于便携 zip＝fenestra#20 口径）。
"""
from __future__ import annotations

import argparse
import base64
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

# 单独使用时提示走 fns release 编排（只走 stderr＝stdout 的清单行判据不受影响；
# 编排调用会置 FNS_ORCHESTRATION=1 抑制本行）。
if not os.environ.get("FNS_ORCHESTRATION"):
    print(
        "[notice] scripts/gen_release_manifest.py 是 v2 清单生成器；整链发布请改用 "
        "'fns release --dir <项目根>'（docs/catchup-release-chain.md §7/§8）",
        file=sys.stderr,
    )

SCHEMA = 2
FORMAT = "fns-v2"
# 平台名与清单 platform 字段同形；顺序即 files[] 的平台排列次序。
PLATFORMS = ("windows", "macos", "linux")
ARCHIVE_SUFFIXES = (".zip", ".tar.gz", ".tgz", ".appimage", ".dmg", ".pkg", ".exe")
# 可安装形态优先（客户端取 files[] 第一个匹配项）。
INSTALLER_SUFFIXES = (".exe", ".dmg", ".pkg", ".appimage")
VERSION_RE = re.compile(r"^\d+\.\d+\.\d+$")
KEY_RE = re.compile(r"^[0-9a-fA-F]{128}$")


def platform_of(name: str) -> str:
    lower = name.lower()
    for platform in PLATFORMS:
        if platform in lower:
            return platform
    return ""


def arch_of(name: str) -> str:
    """从产物名推断架构；推不出＝留空（清单侧「不限」，客户端任何宿主都可取用）。"""
    lower = name.lower()
    if "arm64" in lower or "aarch64" in lower:
        return "arm64"
    if "x64" in lower or "x86_64" in lower or "amd64" in lower:
        return "x64"
    return ""


def digest_and_size(path: Path) -> tuple[str, int]:
    """流式 SHA-512（base64，标准字母表＋填充）与字节数——与客户端边下边算的同形口径。"""
    hasher = hashlib.sha512()
    size = 0
    with path.open("rb") as handle:
        while chunk := handle.read(1024 * 1024):
            hasher.update(chunk)
            size += len(chunk)
    return base64.b64encode(hasher.digest()).decode("ascii"), size


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--assets", required=True, help="发布产物目录")
    parser.add_argument("--out-dir", required=True, help="清单输出目录")
    parser.add_argument("--version", required=True, help="major.minor.patch")
    parser.add_argument("--release-seq", required=True, type=int)
    parser.add_argument("--channel", required=True, choices=("stable", "beta"))
    parser.add_argument("--base-url", required=True, help="发布资产下载前缀，不含文件名")
    parser.add_argument("--notes", default="")
    parser.add_argument("--product", default="", help="清单 product 字段；缺省＝不按产品名收窄")
    parser.add_argument("--key-id", default="", help="信封 key_id；多密钥轮换时必填")
    parser.add_argument("--signer", default="", help="fns-sign 可执行文件路径")
    parser.add_argument("--from-latest-yml", default="",
                        help="electron 风格 latest.yml：摘要与体积以它为准，但仍逐个核对盘上字节")
    return parser.parse_args()


def sign_payload(signer: str, key_hex: str, payload: Path, envelope: Path,
                 key_id: str) -> None:
    """把私钥写入临时文件后调用 fns-sign，避免密钥出现在命令行参数里。"""
    fd, key_path = tempfile.mkstemp(prefix="fns-release-key.", suffix=".hex")
    try:
        with os.fdopen(fd, "w", encoding="ascii") as handle:
            handle.write(key_hex)
        os.chmod(key_path, 0o600)
        command = [signer, "sign", "--manifest", str(payload), "--key", key_path,
                   "--out", str(envelope)]
        if key_id:
            command += ["--key-id", key_id]
        subprocess.run(command, check=True)
    finally:
        try:
            os.unlink(key_path)
        except OSError:
            pass


def strip_scalar(text: str) -> str:
    value = text.strip()
    if len(value) >= 2 and value[0] == value[-1] and value[0] in "\"'":
        return value[1:-1]
    return value


def base_name(text: str) -> str:
    """取 url 末段：可能是 Windows 反斜杠形态或带目录的相对路径。"""
    return text.replace("\\", "/").rstrip("/").split("/")[-1]
def read_latest_yml(path: Path) -> list[dict[str, str]]:
    """只解析 latest.yml 的已知形态（顶层标量＋files[] 的 url/sha512/size）。

    不引 PyYAML 依赖，且**遇到不认识的形态就报错**而不是尽力猜——静默漏读一格
    files[] 就等于发出一份缺产物的清单。返回 files[]（每格 dict）。
    """
    entries: list[dict[str, str]] = []
    current: dict[str, str] | None = None
    in_files = False
    for raw in path.read_text(encoding="utf-8").splitlines():
        line = raw.rstrip("\r")
        if not line.strip() or line.lstrip().startswith("#"):
            continue
        if not line.startswith((" ", "\t")):
            key, _, value = line.partition(":")
            key = key.strip()
            if key == "files":
                if value.strip() not in ("", "[]"):
                    raise ValueError(f"files 不是块级列表: {line!r}")
                in_files = True
                continue
            in_files = False
            if key in ("version", "path", "sha512", "sha256", "releaseDate"):
                continue
            raise ValueError(f"未预期的顶层键: {key}")
        if not in_files:
            raise ValueError(f"缩进内容不在 files 之下: {line!r}")
        body = line.strip()
        if body.startswith("- "):
            current = {}
            entries.append(current)
            body = body[2:].strip()
        if current is None:
            raise ValueError(f"files 条目缺少 '- ' 起始: {line!r}")
        key, _, value = body.partition(":")
        key = key.strip()
        if key not in ("url", "sha512", "size"):
            raise ValueError(f"未预期的 files 字段: {key}")
        current[key] = strip_scalar(value)
    if not entries:
        raise ValueError("latest.yml 没有 files[] 条目")
    for entry in entries:
        missing = [k for k in ("url", "sha512", "size") if not entry.get(k)]
        if missing:
            raise ValueError(f"files 条目缺字段 {missing}: {entry}")
    return entries


def version_of_latest(path: Path) -> str:
    for raw in path.read_text(encoding="utf-8").splitlines():
        line = raw.rstrip("\r")
        if line.startswith("version:"):
            return strip_scalar(line.split(":", 1)[1])
    return ""


def files_from_assets(assets_dir: Path, base_url: str) -> list[dict[str, object]]:
    candidates: dict[str, list[Path]] = {}
    for asset in sorted(assets_dir.iterdir()):
        if not asset.is_file() or not asset.name.lower().endswith(ARCHIVE_SUFFIXES):
            continue
        platform = platform_of(asset.name)
        if not platform:
            print(f"::warning::无法识别平台，跳过清单生成: {asset.name}")
            continue
        candidates.setdefault(platform, []).append(asset)

    files: list[dict[str, object]] = []
    for platform in PLATFORMS:
        assets = candidates.get(platform, [])
        # 可安装形态在前，同类按名字定序＝同一输入同一清单字节（信封可复算）。
        for asset in sorted(assets, key=lambda p: (0 if p.name.lower().endswith(
                INSTALLER_SUFFIXES) else 1, p.name.lower())):
            sha512_b64, size = digest_and_size(asset)
            entry: dict[str, object] = {
                "url": f"{base_url}/{urllib.parse.quote(asset.name)}",
                "sha512": sha512_b64,
                "size": size,
                "platform": platform,
            }
            arch = arch_of(asset.name)
            if arch:
                entry["arch"] = arch
            files.append(entry)
            print(f"file[{platform}/{arch or 'any'}] {asset.name} size={size} sha512={sha512_b64}")
    if not files:
        print("::error::未在资产目录中找到可发布产物")
        raise SystemExit(1)
    return files


def files_from_latest(yml: Path, assets_dir: Path, base_url: str,
                      version: str) -> list[dict[str, object]]:
    """latest.yml 提供摘要口径，盘上字节提供事实：两者逐个核对，不符即红。

    URL 一律按本发布的 base_url ＋ 文件名重建——清单里不会出现来自别处的下载地址。
    """
    declared = version_of_latest(yml)
    if declared and declared != version:
        print(f"::error::latest.yml version={declared} 与本次发布 version={version} 不符")
        raise SystemExit(2)
    by_platform: dict[str, list[dict[str, object]]] = {}
    for entry in read_latest_yml(yml):
        name = base_name(entry["url"])
        asset = assets_dir / name
        if not asset.is_file():
            print(f"::error::latest.yml 指向的产物不在资产目录: {name}")
            raise SystemExit(2)
        sha512_b64, size = digest_and_size(asset)
        if sha512_b64 != entry["sha512"]:
            print(f"::error::{name} 的盘上 SHA-512 与 latest.yml 不符（清单摘要不可信，停手）")
            raise SystemExit(2)
        if size != int(entry["size"]):
            print(f"::error::{name} 的盘上体积 {size} 与 latest.yml {entry['size']} 不符")
            raise SystemExit(2)
        platform = platform_of(name)
        if not platform:
            print(f"::warning::latest.yml 条目无法识别平台，跳过: {name}")
            continue
        item: dict[str, object] = {
            "url": f"{base_url}/{urllib.parse.quote(name)}",
            "sha512": sha512_b64,
            "size": size,
            "platform": platform,
        }
        arch = arch_of(name)
        if arch:
            item["arch"] = arch
        by_platform.setdefault(platform, []).append(item)
        print(f"file[{platform}/{arch or 'any'}] {name} size={size}（latest.yml 核对一致）")

    files: list[dict[str, object]] = []
    for platform in PLATFORMS:
        items = by_platform.get(platform, [])
        items.sort(key=lambda d: (0 if str(d["url"]).lower().endswith(INSTALLER_SUFFIXES) else 1,
                                 str(d["url"]).lower()))
        files.extend(items)
    if not files:
        print("::error::latest.yml 未产出任何可用产物条目")
        raise SystemExit(1)
    return files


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
    base_url = args.base_url.rstrip("/")

    if args.from_latest_yml:
        yml = Path(args.from_latest_yml)
        if not yml.is_file():
            print(f"::error::latest.yml 不存在: {yml}")
            return 2
        files = files_from_latest(yml, assets_dir, base_url, args.version)
    else:
        files = files_from_assets(assets_dir, base_url)

    manifest: dict[str, object] = {
        "schema": SCHEMA,
        "format": FORMAT,
        "version": args.version,
        "release_seq": args.release_seq,
        "channel": args.channel,
        "releaseNotes": args.notes,
        "files": files,
    }
    if args.product:
        manifest["product"] = args.product

    payload = out_dir / "manifest-feed.payload.json"
    # 键序固定＝同一输入产出同一字节序列，签名与摘要都可复算（ensure_ascii 保 payload 纯 ASCII）。
    payload.write_text(json.dumps(manifest, separators=(",", ":"), ensure_ascii=True) + "\n",
                       encoding="utf-8")
    print(f"manifest payload: {payload.name} files={len(files)}")

    key_hex = os.environ.get("FNS_UPDATE_SIGNING_KEY", "").strip()
    if not key_hex:
        print("::warning::FNS_UPDATE_SIGNING_KEY 未配置，只生成未签名 payload（客户端无法验签）")
        return 0
    if not KEY_RE.match(key_hex):
        print("::error::FNS_UPDATE_SIGNING_KEY 必须是 128 位十六进制（seed||public_key）")
        return 2
    if not args.signer or not Path(args.signer).is_file():
        print(f"::error::找不到签名工具: {args.signer or '<empty>'}")
        return 2
    envelope = out_dir / "manifest-feed.json"
    sign_payload(args.signer, key_hex, payload, envelope, args.key_id)
    print(f"manifest signed -> {envelope.name}"
          f"{'' if not args.key_id else f' key_id={args.key_id}'}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
