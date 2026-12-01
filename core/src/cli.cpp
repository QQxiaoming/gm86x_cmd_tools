#include "cli.hpp"

#include <stdexcept>
#include <string_view>

namespace gm86x {
namespace {

enum class OptionKind { Unknown, Flag, Value };

OptionKind global_option(std::string_view option, CliTransport transport) {
    if (option == "-h" || option == "--help" || option == "-V" || option == "--version" ||
        option == "--end-update" || option == "--list-devices" ||
        (transport == CliTransport::WindowsUvc && (option == "-x" || option == "--debug")))
        return OptionKind::Flag;
    if (option == "--sn" || option == "--seq" || option == "-r" || option == "--retries" ||
        option == "--interval" || option == "--buffer-updates" || option == "--wait-state" ||
        (transport == CliTransport::WindowsUvc ? option == "-t" : option == "-i"))
        return OptionKind::Value;
    if (transport == CliTransport::I2c) {
        if (option == "-b" || option == "--bus" || option == "-a" || option == "--addr" ||
            option == "-s" || option == "--scan")
            return OptionKind::Value;
    } else if (option == "-v" || option == "--vid" || option == "-p" || option == "--pid" ||
               option == "-n" || option == "--index") {
        return OptionKind::Value;
    }
    return OptionKind::Unknown;
}

bool command_option_has_value(std::string_view command, std::string_view option) {
    if (command == "de100-dump-registers")
        return option == "-o" || option == "--output" || option == "--module" ||
               option == "--start" || option == "--end";
    if (command == "de100-record-aec")
        return option == "-o" || option == "--output" || option == "--count" ||
               option == "--interval-ms" || option == "--device" || option == "--firmware" ||
               option == "--sensor";
    if (command == "percipio-debug-run-bin")
        return option == "--args-file" || option == "--result-size" || option == "--out";
    return false;
}

} // namespace

std::vector<std::string> normalize_global_options(const std::vector<std::string> &arguments,
                                                  CliTransport transport) {
    if (arguments.size() < 2)
        return arguments;
    std::size_t command_index = 1;
    while (command_index < arguments.size() && arguments[command_index].starts_with('-')) {
        if (arguments[command_index] == "--")
            return arguments;
        const auto kind = global_option(arguments[command_index], transport);
        if (kind == OptionKind::Unknown)
            return arguments;
        if (kind == OptionKind::Value) {
            if (command_index + 1 >= arguments.size())
                return arguments;
            command_index += 2;
        } else {
            ++command_index;
        }
    }
    if (command_index >= arguments.size())
        return arguments;

    std::vector<std::string> result(arguments.begin(), arguments.begin() + command_index);
    std::vector<std::string> command_args;
    const auto &command = arguments[command_index];
    for (std::size_t i = command_index + 1; i < arguments.size(); ++i) {
        const auto &arg = arguments[i];
        if (arg == "--") {
            command_args.insert(command_args.end(), arguments.begin() + i + 1, arguments.end());
            break;
        }
        if (command_option_has_value(command, arg)) {
            command_args.push_back(arg);
            if (i + 1 < arguments.size())
                command_args.push_back(arguments[++i]);
            continue;
        }
        const auto kind = global_option(arg, transport);
        if (kind == OptionKind::Unknown) {
            command_args.push_back(arg);
            continue;
        }
        result.push_back(arg);
        if (kind == OptionKind::Value) {
            if (i + 1 >= arguments.size() || arguments[i + 1].starts_with("--") ||
                global_option(arguments[i + 1], transport) != OptionKind::Unknown)
                throw std::invalid_argument("missing value for global option: " + arg);
            result.push_back(arguments[++i]);
        }
    }
    result.push_back(command);
    result.insert(result.end(), command_args.begin(), command_args.end());
    return result;
}

} // namespace gm86x
