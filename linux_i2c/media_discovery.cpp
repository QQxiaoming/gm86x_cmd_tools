#include "media_discovery.hpp"
#include <cstdio>
#include <filesystem>
#include <regex>
#include <stdexcept>
#include <fstream>
#include <set>

namespace gm86x {

static std::vector<DeviceAddress> find_devices(bool first_only, const std::filesystem::path &v4l_class_path) {
    const std::regex id_pattern(R"(GM800 IR_L\s+([0-9]+)-([0-9a-fA-F]{4})\s*$)");
    std::vector<DeviceAddress> devices;
    std::set<std::pair<std::string, std::uint8_t>> seen;
    
    // 1. 换个思路：先通过必然存在的 video4linux 类别寻找子设备名称
    if (!std::filesystem::exists(v4l_class_path)) {
        throw std::runtime_error("sysfs video4linux class path not found");
    }

    for (const auto &entry : std::filesystem::directory_iterator(v4l_class_path)) {
        const auto subdev_name = entry.path().filename().string();
        if (subdev_name.rfind("v4l-subdev", 0) != 0)
            continue;

        // 2. 读取子设备名字
        std::ifstream name_file(entry.path() / "name");
        if (!name_file.is_open())
            continue;

        std::string line;
        if (std::getline(name_file, line)) {
            std::smatch match;
            if (!std::regex_search(line, match, id_pattern))
                continue;

            const auto bus = match[1].str();
            const auto ir_alias = std::stoul(match[2].str(), nullptr, 16);

            // IR_L may be at the start or at offset two of a four-alias group.
            if (ir_alias < 0x66 || ir_alias > 0x7f)
                continue;
            const auto offset = (ir_alias - 0x66) % 4;
            if (offset != 0 && offset != 2)
                continue;
            const auto first_alias = ir_alias - offset;
            if (first_alias + 3 <= 0x7f) {
                const auto control_address = 0x1a + (first_alias - 0x66) / 4;
                
                // 5. 【核心】：寻找这个子设备属于哪个 media 节点
                // 在内核设备模型中，该子设备的父级目录或同级 device 目录下会有 mediaX 的引用
                // 常见的 Jetson 拓扑路径为: /sys/class/video4linux/v4l-subdevX/device/mediaX
                std::string dev_path = "/dev/media0"; // 安全的默认 fallback
                
                std::filesystem::path parent_device_path = entry.path() / "device";
                if (std::filesystem::exists(parent_device_path)) {
                    for (const auto &p_entry : std::filesystem::directory_iterator(parent_device_path)) {
                        const auto p_name = p_entry.path().filename().string();
                        // 寻找名字叫 media0, media1 ... 的目录或软链接
                        if (p_name.rfind("media", 0) == 0) {
                            dev_path = "/dev/" + p_name;
                            break;
                        }
                    }
                }

                DeviceAddress found{
                    bus,
                    static_cast<std::uint8_t>(control_address),
                    dev_path // 这里动态返回了它所属的 /dev/mediaX
                };
                if (seen.emplace(found.bus, found.address).second) {
                    devices.push_back(std::move(found));
                    if (first_only)
                        return devices;
                }
            }
        }
    }

    if (devices.empty() && first_only)
        throw std::runtime_error("no GM800 IR_L with a valid I2C group alias found; use --scan 0 -b <bus> -a <addr> for manual selection");
    return devices;
}

DeviceAddress discover_device() {
    return find_devices(true, "/sys/class/video4linux").front();
}

std::vector<DeviceAddress> discover_devices() {
    return discover_devices("/sys/class/video4linux");
}

std::vector<DeviceAddress> discover_devices(const std::filesystem::path &v4l_class_path) {
    return find_devices(false, v4l_class_path);
}

} // namespace gm86x
