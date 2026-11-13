#pragma once

#include <string>
#include <vector>

namespace gm86x {

enum class CliTransport { I2c, LinuxUvc, WindowsUvc };

std::vector<std::string> normalize_global_options(const std::vector<std::string> &arguments,
                                                  CliTransport transport);

} // namespace gm86x
