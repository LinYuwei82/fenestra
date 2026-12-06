#!/usr/bin/env bash
# macOS 代码签名（凭据就绪即生效）。
#
# 用法：
#   scripts/sign_macos.sh --path build/fns
#   scripts/sign_macos.sh --path build/Release --identity "Developer ID Application: ..."
#
# 凭据来源：
#   - 本机钥匙串中已有的 Developer ID Application 证书（自动探测）；
#   - 或 CI Secrets 注入的 FNS_MACOS_SIGN_P12_BASE64 + FNS_MACOS_SIGN_P12_PASSWORD
#     （脚本会创建临时钥匙串导入证书，退出时删除）。
# 找不到证书时跳过签名，输出 FNS_SIGNING_STATUS=unsigned，不视为失败。
set -eu
set -o pipefail

# #10 WP-F 弃用提示（§7/§8）：fns 编排调用会置 FNS_ORCHESTRATION=1 抑制本行，stdout 判据不受影响。
if [[ -z "${FNS_ORCHESTRATION:-}" ]]; then
    echo "[deprecated] scripts/sign_macos.sh 是旧发布入口，现仅作 fns release 的编排壳；单独使用请改用 'fns release --dir <项目根>'（docs/catchup-release-chain.md §7/§8）" >&2
fi

path="build"
identity="${FNS_MACOS_SIGN_IDENTITY:-}"
entitlements=""

while [[ $# -gt 0 ]]; do
    case "$1" in
        --path)
            path="$2"
            shift 2
            ;;
        --identity)
            identity="$2"
            shift 2
            ;;
        --entitlements)
            entitlements="$2"
            shift 2
            ;;
        *)
            echo "unknown argument: $1" >&2
            exit 2
            ;;
    esac
done

set_status() {
    echo "signing status: $1"
    if [[ -n "${GITHUB_ENV:-}" ]]; then
        echo "FNS_SIGNING_STATUS=$1" >>"$GITHUB_ENV"
    fi
}

temp_keychain=""
temp_p12=""
cleanup() {
    if [[ -n "$temp_keychain" ]]; then
        security delete-keychain "$temp_keychain" 2>/dev/null || true
    fi
    if [[ -n "$temp_p12" ]]; then
        rm -f "$temp_p12"
    fi
}
trap cleanup EXIT

if [[ ! -e "$path" ]]; then
    echo "signing target not found: $path" >&2
    exit 1
fi

# 从 Secrets 导入 P12 到临时钥匙串；本机已有证书时无需该分支。
if [[ -z "$identity" && -n "${FNS_MACOS_SIGN_P12_BASE64:-}" && -n "${FNS_MACOS_SIGN_P12_PASSWORD:-}" ]]; then
    temp_p12="$(mktemp /tmp/fns-sign.XXXXXX.p12)"
    printf '%s' "$FNS_MACOS_SIGN_P12_BASE64" | openssl base64 -A -d >"$temp_p12"
    keychain_password="$(uuidgen)"
    temp_keychain="$(mktemp -u /tmp/fns-sign.XXXXXX.keychain-db)"
    security create-keychain -p "$keychain_password" "$temp_keychain"
    security set-keychain-settings -lut 21600 "$temp_keychain"
    security unlock-keychain -p "$keychain_password" "$temp_keychain"
    security import "$temp_p12" -k "$temp_keychain" -P "$FNS_MACOS_SIGN_P12_PASSWORD" \
        -T /usr/bin/codesign >/dev/null
    security set-key-partition-list -S apple-tool:,apple: \
        -k "$keychain_password" "$temp_keychain" >/dev/null
    existing_keychains="$(security list-keychains -d user | tr -d '"' | tr '\n' ' ')"
    # shellcheck disable=SC2086
    security list-keychains -d user -s "$temp_keychain" $existing_keychains
fi

if [[ -z "$identity" ]]; then
    if [[ -n "$temp_keychain" ]]; then
        identity="$(security find-identity -v -p codesigning "$temp_keychain" 2>/dev/null |
            sed -n 's/.*"\(.*Developer ID Application.*\)"/\1/p' | head -1)"
    else
        identity="$(security find-identity -v -p codesigning 2>/dev/null |
            sed -n 's/.*"\(.*Developer ID Application.*\)"/\1/p' | head -1)"
    fi
fi

if [[ -z "$identity" ]]; then
    echo "no Developer ID Application certificate; skip signing"
    set_status unsigned
    exit 0
fi

files=()
if [[ -f "$path" ]]; then
    files+=("$path")
else
    while IFS= read -r -d '' candidate; do
        files+=("$candidate")
    done < <(find "$path" -type f \( -perm -111 -o -name '*.dylib' \) -print0)
fi

signed=0
for file in "${files[@]}"; do
    if ! file -b "$file" | grep -q 'Mach-O'; then
        continue
    fi
    args=(--force --timestamp --options runtime --sign "$identity")
    if [[ -n "$entitlements" ]]; then
        args+=(--entitlements "$entitlements")
    fi
    codesign "${args[@]}" "$file"
    codesign --verify --strict "$file"
    signed=$((signed + 1))
done

if [[ "$signed" -eq 0 ]]; then
    echo "no Mach-O files found under $path"
    set_status unsigned
    exit 0
fi

echo "signed $signed file(s) with: $identity"
set_status signed
