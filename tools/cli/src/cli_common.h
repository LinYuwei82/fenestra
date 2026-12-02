#pragma once

#include <string>

namespace fns::cli {

// 打印错误并累计失败次数；命令随后仍返回各自的退出码。
void fail(const std::string& message);

}  // namespace fns::cli
