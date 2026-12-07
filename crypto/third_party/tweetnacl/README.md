# TweetNaCl（vendored）

- 许可：public domain（公有领域），作者 Daniel J. Bernstein、Bernard van Gastel、Wesley Janssen、
  Tanja Lange、Peter Schwabe、Sjaak Smetsers。
- 来源：<https://tweetnacl.cr.yp.to/20140427/tweetnacl.c>，以及同目录同一发布版本的
  <https://tweetnacl.cr.yp.to/20140427/tweetnacl.h>。
- 文件：`tweetnacl.c`（约 16.6 KB / 810 行）与 `tweetnacl.h`（声明与宏），均为官方原样，
  未做任何修改。
- 用途：仅用于 Ed25519 **验签**（`crypto_sign_open`）。本项目不生成密钥、不签名，
  因此 `randombytes` 由 `updater/src/tweetnacl_randombytes.cpp` 提供空实现以解析链接符号。
- 行数约定：`tweetnacl.c` 超过仓库“单文件 ≤ 500 行”的约定；作为第三方 vendored 文件豁免该约定。
