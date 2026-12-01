// TweetNaCl 仅在 crypto_sign_keypair / crypto_box_keypair 中调用 randombytes 生成随机种子。
// 本项目只做验签（crypto_sign_open），不会走到这些路径；
// 保留空实现仅为在链接阶段解析 tweetnacl.c 中的 randombytes 符号。
extern "C" void randombytes(unsigned char*, unsigned long long) {}
