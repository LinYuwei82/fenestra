// 自动生成，请勿手改
#include <cstddef>
#include <iterator>
#include "fns/command_runtime.h"

namespace fns::gen {

static fns::Value fn_greet(fns::Value::View args) {
    auto arg0 = args.require<std::string>("name");
    return fns::Value::from(::greet(arg0));
}

static fns::Value fn_read_file(fns::Value::View args) {
    auto arg0 = fns::Codec<ReadFileArgs>::from(args.at("args"));
    auto result = ::read_file(arg0);
    if (!result) return fns::Value::error(result.error());
    return fns::Value::from(*result);
}

const fns::CommandEntry kCommands[] = {
    {"greet", fn_greet, "app.greet", fns::ExecOn::Main, 30000, false},
    {"read_file", fn_read_file, "fs.read", fns::ExecOn::Worker, 5000, false},
};
constexpr std::size_t kCommandCount = std::size(kCommands);

}  // namespace fns::gen
