#!/usr/bin/env bash
# macOS 公证与 staple（凭据就绪即生效）。
#
# 用法：
#   scripts/notarize_macos.sh --artifact build/Fenestra-macos.zip
#
# 凭据来源（按优先级）：
#   1. 环境变量 FNS_NOTARY_APPLE_ID / FNS_NOTARY_PASSWORD / FNS_NOTARY_TEAM_ID（CI Secrets）；
#   2. 本机钥匙串 profile（默认 fenestra-notary，由 notarytool store-credentials 创建）。
# 两者都不可用时跳过公证并输出 FNS_NOTARY_STATUS=skipped，不视为失败。
#
# staple 仅适用于 .app / .dmg / .pkg；zip 内的签名在解压后仍有效，
# 但 Apple 不支持对 zip 直接 staple，脚本会明确跳过。
set -eu
set -o pipefail

artifact=""
profile="fenestra-notary"

while [[ $# -gt 0 ]]; do
    case "$1" in
        --artifact)
            artifact="$2"
            shift 2
            ;;
        --profile)
            profile="$2"
            shift 2
            ;;
        *)
            echo "unknown argument: $1" >&2
            exit 2
            ;;
    esac
done

set_status() {
    echo "notary status: $1"
    if [[ -n "${GITHUB_ENV:-}" ]]; then
        echo "FNS_NOTARY_STATUS=$1" >>"$GITHUB_ENV"
    fi
}

if [[ -z "$artifact" || ! -e "$artifact" ]]; then
    echo "artifact not found: ${artifact:-<empty>}" >&2
    exit 1
fi

auth=()
if [[ -n "${FNS_NOTARY_APPLE_ID:-}" && -n "${FNS_NOTARY_PASSWORD:-}" &&
    -n "${FNS_NOTARY_TEAM_ID:-}" ]]; then
    auth=(--apple-id "$FNS_NOTARY_APPLE_ID" --password "$FNS_NOTARY_PASSWORD"
        --team-id "$FNS_NOTARY_TEAM_ID")
elif xcrun notarytool history --keychain-profile "$profile" >/dev/null 2>&1; then
    auth=(--keychain-profile "$profile")
else
    echo "no notary credentials (env or keychain profile '$profile'); skip notarization"
    set_status skipped
    exit 0
fi

output="$(mktemp /tmp/fns-notary.XXXXXX.json)"
trap 'rm -f "$output"' EXIT

xcrun notarytool submit "$artifact" "${auth[@]}" --wait --output-format json | tee "$output"
submission_id="$(sed -n 's/.*"id" *: *"\([^"]*\)".*/\1/p' "$output" | head -1)"
status="$(sed -n 's/.*"status" *: *"\([^"]*\)".*/\1/p' "$output" | head -1)"

if [[ "$status" != "Accepted" ]]; then
    echo "notarization failed with status: ${status:-unknown}" >&2
    if [[ -n "$submission_id" ]]; then
        xcrun notarytool log "$submission_id" "${auth[@]}" || true
    fi
    set_status failed
    exit 1
fi

case "$artifact" in
    *.app|*.dmg|*.pkg)
        xcrun stapler staple "$artifact"
        xcrun stapler validate "$artifact"
        set_status notarized
        ;;
    *)
        echo "stapler skipped: $artifact is not .app/.dmg/.pkg (zip cannot be stapled)"
        set_status notarized
        ;;
esac
