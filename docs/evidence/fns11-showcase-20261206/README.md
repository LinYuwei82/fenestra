# fns11 WP-B/WP-C showcase 证据档（macOS，2026-12-06）

| 件 | 内容 |
| --- | --- |
| `mac-e2e.txt` | ctest e2e_showcase_clipboard Passed＋直跑判定行与 exit=0＋落盘回读 |
| `mac-mutations.txt` | 变异 A（事件断供＝有界超时红）／变异 B（去重删除＝快红）＋还原核验；含「长度锚补强」判例 |
| `mac-package.txt` | `fns package --targets zip` 实拍（产物名带版本三元组） |
| `mac-e2e-editor.txt` | WP-C：ctest 双 showcase 并跑＋直跑 exit=0＋相对目录修复实拍＋macOS 启动队列面说明 |
| `mac-mutations-editor.txt` | WP-C：变异 A（镜像断供）／B（放行断供）＋还原核验＋未做变异面如实标注 |
| `mac-package-editor.txt` | WP-C：`fns package --targets zip` 实拍 |

平台面口径：本档只覆盖 macOS 本机面。Windows/Linux e2e 与打包＝待对应 HEAD 的
CI per-job 定账（`e2e;gui` 标签、Windows 无桌面 77 跳过语义已随注册生效）；
定账前 README 能力表不称三平台全绿。设计真源＝`docs/catchup-showcase.md`（钉 `a659493`）。
