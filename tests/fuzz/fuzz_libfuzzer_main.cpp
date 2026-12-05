// libFuzzer 入口：仅在 -DFENESTRA_ENABLE_FUZZING=ON 的专用构建目录里编译。
#include <cstddef>
#include <cstdint>

#include "fuzz_harness.h"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    (void)fns::fuzz::run_once(data, size);
    return 0;
}
