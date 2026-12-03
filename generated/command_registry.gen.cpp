// 自动生成，请勿手改
#include <cstddef>
#include <iterator>
#include <string_view>
#include <utility>
#include "fns/command_runtime.h"
#include "commands.h"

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
    {"greet", fn_greet, "app.greet", fns::ExecOn::Worker, 30000, false, false, false},
    {"read_file", fn_read_file, "fs.read", fns::ExecOn::Worker, 5000, false, false, false},
};

void register_commands(::fns::kernel::CommandRegistry& registry) {
    for (const auto& entry : kCommands) {
        ::fns::kernel::CommandDescriptor descriptor;
        descriptor.name = entry.name;
        descriptor.capability = entry.capability;
        descriptor.exec_on = entry.exec_on;
        descriptor.timeout_ms = entry.timeout_ms;
        descriptor.one_way = entry.one_way;
        descriptor.sync_ok = entry.sync_ok;
        descriptor.interactive = entry.interactive;
        descriptor.handler = [fn = entry.fn](std::string_view payload)
            -> ::fns::kernel::CommandResult {
            auto value = ::fns::Value::parse(payload);
            if (!value) {
                return std::unexpected(::fns::kernel::Status::InvalidArgument);
            }
            ::fns::Value result = fn(value->view());
            if (result.is_error()) {
                // expected<T, Error> 的错误消息作为 detail 进入错误信封，不再丢弃。
                return std::unexpected(::fns::kernel::CommandError{
                    ::fns::kernel::Status::Failed, result.error_message()});
            }
            return result.to_json();
        };
        registry.add(std::move(descriptor));
    }
}

}  // namespace fns::gen
