#!/bin/zsh
# 应用级 macOS 更新 e2e（需真人在显示器前点击，SSH 无法驱动 GUI：TCC 拒绝 osascript 辅助访问）
set -e
export PATH=/opt/homebrew/bin:$PATH
E="$HOME/Projects/mac-evidence"
# 1) 起本地更新服务器（ATS 对 localhost 放行）
lsof -ti tcp:8899 | xargs kill -9 2>/dev/null || true
nohup python3 -m http.server 8899 --bind 127.0.0.1 --directory "$E/srv" >"$E/httpd.log" 2>&1 &
echo "server pid $! on http://127.0.0.1:8899"
# 2) 用白名单目录里的文档启动 0.1.0（/tmp 不在 fs.roots；用 ~/Documents）
mkdir -p ~/Documents && printf '# e2e baseline\n\nline one\n' > ~/Documents/e2e-open.md
rm -f /tmp/mdpad_update_test/mdpad.log
open "$HOME/Applications/mdpad.app" --args ~/Documents/e2e-open.md
echo "已启动 mdpad 0.1.0。请：在窗口内输入文字使文档变脏 → 点『检查更新』→ 点『确定』"
echo "预期：脏文档按原路径保存 → 进程让位 → relaunch 到 0.2.0 → 重新打开该文档。"
echo "核验：mdpad 二进制版本翻转 + /tmp/mdpad_update_test/mdpad.log 出现 instance.released for:relaunch"
