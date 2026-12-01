#pragma once
#include <cstdint>
#include <filesystem>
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
std::vector<DeviceAddress> discover_devices(const std::filesystem::path &v4l_class_path);

} // namespace gm86x