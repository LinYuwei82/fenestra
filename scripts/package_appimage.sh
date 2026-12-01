#!/usr/bin/env bash
# 使用 linuxdeploy 生成 AppImage。--stage-only 仅准备 AppDir，便于 CI 无 FUSE 环境验证。
set -euo pipefail

BINARY=""
NAME="Fenestra"
OUTPUT="."
ICON=""
STAGE_ONLY=0

usage() {
    cat <<'EOF'
用法: package_appimage.sh --binary PATH [选项]
  --binary PATH     要打包的可执行文件（必填）
  --name NAME       AppImage/桌面项名称（默认 Fenestra）
  --output DIR      AppDir 与产物输出目录（默认当前目录）
  --icon PNG        可选应用图标（建议 256x256 PNG）
  --stage-only      只生成 AppDir，不调用 linuxdeploy
EOF
}

while [[ $# -gt 0 ]]; do
    case "$1" in
        --binary) BINARY="${2:-}"; shift 2 ;;
        --name) NAME="${2:-}"; shift 2 ;;
        --output) OUTPUT="${2:-}"; shift 2 ;;
        --icon) ICON="${2:-}"; shift 2 ;;
        --stage-only) STAGE_ONLY=1; shift ;;
        -h|--help) usage; exit 0 ;;
        *) echo "未知参数: $1" >&2; usage >&2; exit 2 ;;
    esac
done

if [[ -z "$BINARY" || ! -x "$BINARY" ]]; then
    echo "可执行文件不存在或不可执行: ${BINARY:-<empty>}" >&2
    exit 2
fi

APP_NAME="$(basename "$BINARY")"
APPDIR="$OUTPUT/AppDir"
rm -rf "$APPDIR"
mkdir -p "$APPDIR/usr/bin" "$APPDIR/usr/share/applications"
install -Dm755 "$BINARY" "$APPDIR/usr/bin/$APP_NAME"

ICON_LINE=""
if [[ -n "$ICON" ]]; then
    if [[ ! -f "$ICON" ]]; then
        echo "图标不存在: $ICON" >&2
        exit 2
    fi
    mkdir -p "$APPDIR/usr/share/icons/hicolor/256x256/apps"
    install -Dm644 "$ICON" "$APPDIR/usr/share/icons/hicolor/256x256/apps/$NAME.png"
    ICON_LINE="Icon=$NAME"
fi

cat > "$APPDIR/usr/share/applications/$NAME.desktop" <<EOF
[Desktop Entry]
Type=Application
Name=$NAME
Exec=$APP_NAME
$ICON_LINE
Categories=Utility;
Terminal=false
EOF

echo "AppDir: $APPDIR"
if [[ "$STAGE_ONLY" -eq 1 ]]; then
    exit 0
fi

LINUXDEPLOY="${LINUXDEPLOY:-}"
if [[ -z "$LINUXDEPLOY" ]]; then
    LINUXDEPLOY="$(command -v linuxdeploy || true)"
fi
if [[ -z "$LINUXDEPLOY" ]]; then
    echo "未找到 linuxdeploy；请安装后重试，或设置环境变量 LINUXDEPLOY=/path/to/linuxdeploy" >&2
    exit 3
fi

ARGS=(--appdir "$APPDIR" --executable "$APPDIR/usr/bin/$APP_NAME"
      --desktop-file "$APPDIR/usr/share/applications/$NAME.desktop" --output appimage)
if [[ -n "$ICON" ]]; then
    ARGS+=(--icon-file "$APPDIR/usr/share/icons/hicolor/256x256/apps/$NAME.png")
fi

cd "$OUTPUT"
"$LINUXDEPLOY" "${ARGS[@]}"
