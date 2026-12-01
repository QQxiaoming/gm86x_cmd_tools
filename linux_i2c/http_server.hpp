#pragma once

#include "commands.hpp"
#include <cstdint>
#include <string>

namespace gm86x {
int run_http_server(CommandContext &context, const std::string &bind_address, std::uint16_t port);
}
