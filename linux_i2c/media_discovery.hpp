#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace gm86x {
struct DeviceAddress {
    std::string bus;
    std::uint8_t address;
    std::string media_device;
};

DeviceAddress discover_device();
std::vector<DeviceAddress> discover_devices();

} // namespace gm86x