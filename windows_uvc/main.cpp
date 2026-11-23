#include "bytes.hpp"
#include "cli.hpp"
#include "commands.hpp"
#include <gm86x/build_info.hpp>
#include "protocol.hpp"
#include "windows_usb_xu.hpp"

#include <chrono>
#include <cstdint>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

const static std::uint8_t i2c_forward_selector = 0x05;
const static std::size_t max_chunk_size = 250;

static void print_help(const std::string &exe_name) {
    const auto name = gm86x::executable_name(exe_name);
    std::cout << R"(Usage:
    )" << name << R"( [global options] <command> [args...]

Global options:
    -V, --version           print version and build information
    -v, --vid <hex>         USB vendor id, default 0x2ac1
    -p, --pid <hex>         USB product id, default 0xfd00
    -n, --index <decimal>   matching device index, default 0
    --sn <serial>           select by camera serial number
                            exclusive with --index
    --list-devices          list candidate devices and their camera serial numbers
    -x, --debug             enable verbose libusb/control-transfer logging

UVC I2C_FORWARD uses fixed XU Control Selector 0x05.
)";
    gm86x::CommandDispatcher::print_help(name);
}

int main(int argc, char **argv) {
    try {
        auto normalized = gm86x::normalize_global_options(
            std::vector<std::string>(argv, argv + argc), gm86x::CliTransport::WindowsUvc);
        std::vector<char *> normalized_argv;
        for (auto &arg : normalized)
            normalized_argv.push_back(arg.data());
        argc = static_cast<int>(normalized_argv.size());
        argv = normalized_argv.data();
        std::uint16_t vendor_id = 0x2ac1;
        std::uint16_t product_id = 0xfd00;
        std::size_t device_index = 0;
        bool index_set = false;
        bool list_devices = false;
        std::optional<std::string> serial;
        std::uint8_t sequence = 1;
        bool debug = false;
        std::optional<bool> buffer_updates;
        std::optional<bool> wait_state;
        bool end_update = false;
        std::size_t retries = 1000;
        auto interval = std::chrono::microseconds(5000);
        int index = 1;

        if (argc < 2) {
            print_help(argv[0]);
            return 1;
        }
        while (index < argc && std::string(argv[index]).starts_with('-')) {
            const std::string option = argv[index++];
            if (option == "--")
                break;
            if (option == "-h" || option == "--help") {
                print_help(argv[0]);
                return 0;
            }
            if (option == "-V" || option == "--version") {
                gm86x::print_build_info(argv[0]);
                return 0;
            }
            if (option == "--list-devices")
                list_devices = true;
            else if ((option == "-v" || option == "--vid") && index < argc)
                vendor_id = gm86x::parse_u16(argv[index++]);
            else if ((option == "-p" || option == "--pid") && index < argc)
                product_id = gm86x::parse_u16(argv[index++]);
            else if ((option == "-n" || option == "--index") && index < argc) {
                device_index = gm86x::parse_u32(argv[index++]);
                index_set = true;
            } else if (option == "--sn" && index < argc) {
                gm86x::set_camera_serial_option(serial, argv[index++]);
            }
            else if (option == "-x" || option == "--debug")
                debug = true;
            else if (option == "--buffer-updates") {
                if (index >= argc || (std::string(argv[index]) != "0" && std::string(argv[index]) != "1"))
                    throw std::invalid_argument("--buffer-updates requires <0|1>");
                buffer_updates = std::string(argv[index++]) == "1";
            } else if (option == "--wait-state") {
                if (index >= argc || (std::string(argv[index]) != "0" && std::string(argv[index]) != "1"))
                    throw std::invalid_argument("--wait-state requires <0|1>");
                wait_state = std::string(argv[index++]) == "1";
            } else if (option == "--end-update")
                end_update = true;
            else if (option == "--seq" && index < argc)
                sequence = gm86x::parse_byte(argv[index++]);
            else if ((option == "-r" || option == "--retries") && index < argc)
                retries = gm86x::parse_u32(argv[index++]);
            else if ((option == "-t" || option == "--interval") && index < argc) {
                const auto seconds = std::stod(argv[index++]);
                if (seconds < 0)
                    throw std::invalid_argument("interval must be >= 0");
                interval = std::chrono::duration_cast<std::chrono::microseconds>(
                    std::chrono::duration<double>(seconds));
            } else
                throw std::invalid_argument("unknown or incomplete option: " + option);
        }
        if (list_devices && (index < argc || serial || index_set))
            throw std::invalid_argument("--list-devices cannot be combined with a command, --sn, or --index");
        if (list_devices && wait_state)
            throw std::invalid_argument("--wait-state cannot be used with --list-devices");
        if (!list_devices && index >= argc)
            throw std::invalid_argument("missing command");
        std::vector<std::string> args;
        for (int i = index + 1; i < argc; ++i)
            args.emplace_back(argv[i]);
        if (serial && index_set)
            throw std::invalid_argument("--sn cannot be combined with --index");
        if (!list_devices && gm86x::CommandDispatcher::run_offline(argv[index], args)) {
            if (serial)
                throw std::invalid_argument("--sn cannot be used with an offline command");
            if (wait_state)
                throw std::invalid_argument("--wait-state cannot be used with an offline command");
            return 0;
        }

        if (serial || list_devices || index_set) {
            const auto count = gm86x::count_usb_xu_targets(vendor_id, product_id);
            std::vector<gm86x::CameraCandidate> labels;
            for (std::size_t i = 0; i < count; ++i)
                labels.push_back({"USB index " + std::to_string(i), {}});
            const auto read_serial = [&](std::size_t i) {
                gm86x::WindowsUsbXuTransport candidate(vendor_id, product_id, i, i2c_forward_selector,
                                                       2000, debug);
                gm86x::ProtocolClient client(candidate);
                client.set_polling(retries, interval);
                return gm86x::read_camera_serial(client, sequence);
            };
            if (list_devices)
                return gm86x::print_camera_devices(std::cout, gm86x::scan_camera_devices(labels, read_serial)) ? 0 : 1;
            if (serial)
                device_index = gm86x::select_camera_by_serial(labels, *serial, read_serial);
            else if (device_index >= count) {
                gm86x::print_camera_devices(std::cerr, gm86x::scan_camera_devices(labels, read_serial));
                throw std::runtime_error("matching USB device index out of range: " + std::to_string(device_index));
            }
        }
        gm86x::WindowsUsbXuTransport transport(vendor_id, product_id, device_index, i2c_forward_selector,
                                               2000, debug);
        gm86x::ProtocolClient client(transport);
        client.set_polling(retries, interval);
        gm86x::print_boot_mode_notice(client, std::cerr);
        if (serial)
            gm86x::verify_camera_serial(client, sequence, *serial);
        if (wait_state)
            client.set_wait_state(*wait_state);
        gm86x::CommandContext context{client, sequence, buffer_updates, end_update};
        context.max_control_transfer_size = max_chunk_size;
        context.max_response_payload_size = max_chunk_size;
        gm86x::CommandDispatcher dispatcher(context);
        return dispatcher.run(argv[index], args);
    } catch (const std::exception &error) {
        std::cerr << "ERROR: " << error.what() << '\n';
        return 1;
    }
}
