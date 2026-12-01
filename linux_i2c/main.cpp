#include "bytes.hpp"
#include "cli.hpp"
#include <gm86x/build_info.hpp>
#include "commands.hpp"
#include "media_discovery.hpp"
#include "protocol.hpp"
#include "linux_i2c.hpp"
#ifndef GM86X_UPGRADE_ONLY
#include "http_server.hpp"
#endif
#include <chrono>
#include <iostream>
#include <sstream>
#include <stdexcept>

static void print_help(const std::string &exe_name) {
    const auto name = gm86x::executable_name(exe_name);
    std::cout << R"(Usage:
    )" << name << R"( [global options] <command> [args...]

Global options:
    -V, --version            print version and build information
    -b, --bus <index>        I2C bus index, default 9
    -a, --addr <7bit_hex>    I2C 7-bit address, default 0x1a
    --sn <serial>            select by camera serial number
    --list-devices           list candidate devices and their camera serial numbers
    -s, --scan <0|1>         resolve I2C bus/address from /dev/media*)";
	gm86x::CommandDispatcher::print_help(name);
#ifndef GM86X_UPGRADE_ONLY
    std::cout << "\n    serve [--bind <ipv4>] [--port <port>]  run HTTP server (Linux I2C)\n";
#endif
}

int main(int argc, char **argv) {
    try {
        auto normalized = gm86x::normalize_global_options(
            std::vector<std::string>(argv, argv + argc), gm86x::CliTransport::I2c);
        std::vector<char *> normalized_argv;
        for (auto &arg : normalized)
            normalized_argv.push_back(arg.data());
        argc = static_cast<int>(normalized_argv.size());
        argv = normalized_argv.data();
        std::string bus = "9";
        std::uint8_t address = 0x1a;
        std::uint8_t sequence = 1;
        bool scan = true;
        bool list_devices = false;
        std::optional<std::string> serial;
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
            if (option == "--list-devices") {
                list_devices = true;
            } else if (option == "--sn" && index < argc) {
                gm86x::set_camera_serial_option(serial, argv[index++]);
            } else if (option == "-s" || option == "--scan") {
                if (index >= argc || (std::string(argv[index]) != "0" && std::string(argv[index]) != "1"))
                    throw std::invalid_argument(option + " requires <0|1>");
                scan = std::string(argv[index++]) == "1";
            } else if (option == "--buffer-updates") {
                if (index >= argc || (std::string(argv[index]) != "0" && std::string(argv[index]) != "1"))
                    throw std::invalid_argument("--buffer-updates requires <0|1>");
                buffer_updates = std::string(argv[index++]) == "1";
            } else if (option == "--wait-state") {
                if (index >= argc || (std::string(argv[index]) != "0" && std::string(argv[index]) != "1"))
                    throw std::invalid_argument("--wait-state requires <0|1>");
                wait_state = std::string(argv[index++]) == "1";
            }
            else if (option == "--end-update")
                end_update = true;
            else if (option == "--seq" && index < argc)
                sequence = gm86x::parse_byte(argv[index++]);
            else if ((option == "-b" || option == "--bus") && index < argc)
                bus = argv[index++];
            else if ((option == "-a" || option == "--addr") && index < argc)
                address = gm86x::parse_byte(argv[index++]);
            else if ((option == "-r" || option == "--retries") && index < argc)
                retries = gm86x::parse_u32(argv[index++]);
            else if ((option == "-i" || option == "--interval") && index < argc) {
                const auto seconds = std::stod(argv[index++]);
                if (seconds < 0)
                    throw std::invalid_argument("interval must be >= 0");
                interval =
                    std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::duration<double>(seconds));
            } else
                throw std::invalid_argument("unknown or incomplete option: " + option);
        }
        const auto device_label = [](const gm86x::DeviceAddress &device) {
            std::ostringstream address_text;
            address_text << "0x" << std::hex << static_cast<unsigned>(device.address);
            gm86x::CameraCandidate candidate{"I2C device", {{"Bus", device.bus}, {"Address", address_text.str()}}};
            if (!device.media_device.empty())
                candidate.details.emplace_back("Media", device.media_device);
            return candidate;
        };
        if (list_devices) {
            if (index < argc || serial)
                throw std::invalid_argument("--list-devices cannot be combined with a command or --sn");
            if (wait_state)
                throw std::invalid_argument("--wait-state cannot be used with --list-devices");
            const auto candidates = scan ? gm86x::discover_devices()
                                         : std::vector<gm86x::DeviceAddress>{{bus, address, {}}};
            std::vector<gm86x::CameraCandidate> labels;
            for (const auto &candidate : candidates)
                labels.push_back(device_label(candidate));
            const auto devices = gm86x::scan_camera_devices(labels, [&](std::size_t i) {
                gm86x::LinuxI2cTransport candidate(candidates[i].bus, candidates[i].address);
                gm86x::ProtocolClient client(candidate);
                client.set_polling(retries, interval);
                return gm86x::read_camera_serial(client, sequence);
            });
            return gm86x::print_camera_devices(std::cout, devices) ? 0 : 1;
        }
        if (index >= argc)
            throw std::invalid_argument("missing command");
        std::vector<std::string> args;
        for (int i = index + 1; i < argc; ++i)
            args.emplace_back(argv[i]);
        if (gm86x::CommandDispatcher::run_offline(argv[index], args)) {
            if (serial)
                throw std::invalid_argument("--sn cannot be used with an offline command");
            if (wait_state)
                throw std::invalid_argument("--wait-state cannot be used with an offline command");
            return 0;
        }
        if (scan) {
            gm86x::DeviceAddress found;
            if (serial) {
                const auto candidates = gm86x::discover_devices();
                std::vector<gm86x::CameraCandidate> labels;
                for (const auto &candidate : candidates)
                    labels.push_back(device_label(candidate));
                const auto selected = gm86x::select_camera_by_serial(labels, *serial, [&](std::size_t i) {
                    gm86x::LinuxI2cTransport candidate(candidates[i].bus, candidates[i].address);
                    gm86x::ProtocolClient client(candidate);
                    client.set_polling(retries, interval);
                    return gm86x::read_camera_serial(client, sequence);
                });
                found = candidates[selected];
            } else
                found = gm86x::discover_device();
            bus = found.bus;
            address = found.address;
        }
        gm86x::LinuxI2cTransport transport(bus, address);
        gm86x::ProtocolClient client(transport);
        client.set_polling(retries, interval);
        gm86x::print_boot_mode_notice(client, std::cerr);
        if (scan) {
            if (std::string(argv[index]) == "gige-get-xml" && args.empty()) {
                std::cerr << "Discovered I2C target: bus=" << bus << " addr=0x"
                          << std::hex << static_cast<int>(address) << std::dec << '\n';
            } else {
                gm86x::CommandGroup::print_section("scan");
                gm86x::CommandGroup::print_field("bus") << bus << '\n';
                gm86x::CommandGroup::print_field("addr") << "0x" << std::hex << static_cast<int>(address) << std::dec << '\n';
            }
        }
        if (serial) {
            if (scan)
                gm86x::verify_camera_serial(client, sequence, *serial);
            else
                gm86x::select_camera_by_serial({device_label({bus, address, {}})}, *serial,
                                               [&](std::size_t) { return gm86x::read_camera_serial(client, sequence); });
        }
        if (wait_state)
            client.set_wait_state(*wait_state);
        gm86x::CommandContext context{client, sequence, buffer_updates, end_update};
#ifndef GM86X_UPGRADE_ONLY
        if (std::string(argv[index]) == "serve") {
            std::string bind_address = "127.0.0.1";
            std::uint16_t port = 8080;
            for (std::size_t i = 0; i < args.size(); ++i) {
                const auto &option = args[i];
                if (option != "--bind" && option != "--port")
                    throw std::invalid_argument("unknown serve option: " + option);
                if (++i == args.size())
                    throw std::invalid_argument(option + " requires a value");
                if (option == "--bind")
                    bind_address = args[i];
                else {
                    port = gm86x::parse_u16(args[i]);
                    if (port == 0) throw std::invalid_argument("serve port must be nonzero");
                }
            }
            return gm86x::run_http_server(context, bind_address, port);
        }
#endif
        gm86x::CommandDispatcher dispatcher(context);
        return dispatcher.run(argv[index], args);
    } catch (const std::exception &error) {
        std::cerr << "ERROR: " << error.what() << '\n';
        return 1;
    }
    return 0;
}