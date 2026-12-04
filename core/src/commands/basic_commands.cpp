#include "basic_commands.hpp"

#include "app_error.h"
#include "bytes.hpp"

#include <algorithm>
#include <cstring>
#include <chrono>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <sstream>
#include <thread>

namespace gm86x::detail {

struct IspVersion {
    std::string current;
    std::string expected;
};

static IspVersion parse_isp_version(const std::vector<std::uint8_t> &payload) {
    IspVersion version{ascii(payload), {}};
    const auto separator = std::find(payload.begin(), payload.end(), 0);
    if (separator != payload.end() && separator + 1 != payload.end()) {
        const auto offset = static_cast<std::size_t>(separator - payload.begin()) + 1;
        version.expected = ascii(payload, offset, payload.size() - offset);
    }
    return version;
}

void BasicCommandGroup::print_probe(const std::vector<std::uint8_t> &data) const {
    print_section("probe");
    print_field("raw_bytes", 17) << hex_bytes(data) << '\n';
    if (data.size() != 6)
        throw std::runtime_error("probe response must contain 6 bytes");
    print_field("magic", 17) << "0x" << hex(data[0], 2) << '\n';
    print_field("version", 17) << "0x" << hex(data[1], 2) << '\n';
    print_field("device_flags", 17) << "0x" << hex(data[2], 2) << '\n';
    print_field("last_error", 17) << "0x" << hex(data[3], 2) << " (" << status_name(data[3]) << ")\n";
    print_field("payload_fifo_size", 17) << read_le_u16(data, 4) << '\n';
}

void BasicCommandGroup::print_imu_samples(const std::vector<std::uint8_t> &payload) const {
    if (payload.empty())
        return;
    const auto count = static_cast<std::size_t>(payload[0]);
    print_section("imu");
    print_field("sample_count") << count << '\n';
    for (std::size_t sample = 0; sample < count; ++sample) {
        const auto base = 1 + sample * 42;
        if (base + 42 > payload.size())
            break;
        const auto data = std::span<const std::uint8_t>(payload);
        print_section("sample " + std::to_string(sample), 2);
        print_field("timestamp_us", 17, 4) << read_le_u64(data.subspan(base)) << '\n';
        print_field("sensor_time_raw", 17, 4) << read_le_u32(data, base + 8) << '\n';
        print_field("sensor_temp_raw", 17, 4) << static_cast<std::int32_t>(read_le_u32(data, base + 12)) << '\n';
        print_field("accel_x_ms2", 17, 4) << std::setprecision(9) << read_float(data, base + 16) << '\n';
        print_field("accel_y_ms2", 17, 4) << read_float(data, base + 20) << '\n';
        print_field("accel_z_ms2", 17, 4) << read_float(data, base + 24) << '\n';
        print_field("gyro_x_rad_s", 17, 4) << read_float(data, base + 28) << '\n';
        print_field("gyro_y_rad_s", 17, 4) << read_float(data, base + 32) << '\n';
        print_field("gyro_z_rad_s", 17, 4) << read_float(data, base + 36) << '\n';
        print_field("valid_flags", 17, 4) << "0x" << hex(payload[base + 41], 2) << '\n';
    }
}

const char *BasicCommandGroup::isp_model_name(std::uint8_t model) const {
    switch (model) {
    case 0:
        return "none";
    case 1:
        return "gl3008";
    case 2:
        return "gl3009";
    case 3:
        return "xj2875";
    default:
        return "unknown";
    }
}

void BasicCommandGroup::print_status(const std::vector<std::uint8_t> &payload) const {
    if (payload.size() < 162)
        throw std::runtime_error("get-status payload must contain 162 bytes");
    const auto data = std::span<const std::uint8_t>(payload);
    const auto u32 = [&data](std::size_t offset) {
        if (offset + 4 > data.size())
            throw std::runtime_error("short u32 status field");
        return read_le_u32(data, offset);
    };
    const auto u64 = [&data](std::size_t offset) {
        return read_le_u64(data, offset);
    };

    constexpr int width = 17;
    constexpr int indent = 4;

    print_section("status");

    print_section("init", 2);
    print_field("init_time", width, indent) << u32(158) << '\n';

    print_section("cpu", 2);
    print_field("usage", width, indent) << static_cast<unsigned>(data[1]) << "%\n";
    print_field("idle", width, indent) << static_cast<unsigned>(data[0]) << "%\n";

    print_section("gmsl", 2);
    print_field("i2c", width, indent) << "0x" << hex(data[11], 2) << '\n';
    print_field("rx", width, indent) << u32(18) << '\n';
    print_field("tx", width, indent) << u32(22) << '\n';
    print_field("out_rst", width, indent) << "0x" << hex(data[2], 2) << '\n';
    print_field("sync_in", width, indent) << u32(3) << '\n';
    print_field("sync_out", width, indent) << u32(7) << '\n';

    print_section("de100", 2);
    print_field("rst", width, indent) << "0x" << hex(data[26], 2) << '\n';
    print_field("stby", width, indent) << "0x" << hex(data[27], 2) << '\n';
    print_field("refclk", width, indent) << "0x" << hex(data[28], 2) << '\n';
    print_field("i2c", width, indent) << "0x" << hex(data[29], 2) << '\n';
    print_field("last_i2c", width, indent) << "0x" << hex(data[30], 2) << " (" << status_name(data[30]) << ")\n";
    print_field("refclk_hz", width, indent) << u32(31) << '\n';

    print_section("isp", 2);
    print_field("rst", width, indent) << "0x" << hex(data[35], 2) << '\n';
    print_field("i2c", width, indent) << "0x" << hex(data[36], 2) << '\n';
    print_field("drv_ready", width, indent) << "0x" << hex(data[37], 2) << '\n';
    print_field("last", width, indent) << "0x" << hex(data[38], 2) << " (" << status_name(data[38]) << ")\n";
    print_field("model", width, indent) << isp_model_name(data[39]) << '\n';
    print_field("name", width, indent) << ascii(data, 40, 16) << '\n';

    print_section("imu", 2);
    print_field("irq", width, indent) << "0x" << hex(data[64], 2) << '\n';
    print_field("cs_accel", width, indent) << "0x" << hex(data[65], 2) << '\n';
    print_field("cs_gyro", width, indent) << "0x" << hex(data[66], 2) << '\n';
    print_field("spi", width, indent) << "0x" << hex(data[67], 2) << '\n';
    print_field("sample_count", width, indent) << "0x" << hex(data[68], 2) << '\n';
    print_field("last", width, indent) << "0x" << hex(data[69], 2) << " (" << status_name(data[69]) << ")\n";
    print_field("valid_flags", width, indent) << "0x" << hex(data[70], 2) << '\n';
    print_field("timestamp_us", width, indent) << u64(71) << '\n';
    print_field("sensor_time", width, indent) << u32(79) << '\n';
    print_field("temp_raw", width, indent) << static_cast<std::int32_t>(u32(83)) << '\n';
    print_field("accel_lsb_per_ms2", width, indent) << std::setprecision(9) << read_float(data, 87) << '\n';
    print_field("gyro_lsb_per_rads", width, indent) << read_float(data, 91) << '\n';
    print_field("accel_ms2", width, indent) << read_float(data, 95) << ' ' << read_float(data, 99) << ' '
                                            << read_float(data, 103) << '\n';
    print_field("gyro_rad_s", width, indent) << read_float(data, 107) << ' ' << read_float(data, 111) << ' '
                                             << read_float(data, 115) << '\n';

    print_section("temp", 2);
    print_field("i2c", width, indent) << "0x" << hex(data[119], 2) << '\n';
    print_field("last", width, indent) << "0x" << hex(data[120], 2) << " (" << status_name(data[120]) << ")\n";
    print_field("valid_flags", width, indent) << "0x" << hex(data[121], 2) << '\n';
    print_field("left_centi_c", width, indent) << read_le_s16(data, 122) << '\n';
    print_field("right_centi_c", width, indent) << read_le_s16(data, 124) << '\n';
    print_field("laser_centi_c", width, indent) << read_le_s16(data, 126) << '\n';
    print_field("laser2_centi_c", width, indent) << read_le_s16(data, 128) << '\n';

    print_section("heap", 2);
    print_field("avail", width, indent) << u32(130) << " bytes\n";
    print_field("largest", width, indent) << u32(134) << " bytes\n";
    print_field("smallest", width, indent) << u32(138) << " bytes\n";
    print_field("free_blocks", width, indent) << u32(142) << '\n';
    print_field("min_ever_free", width, indent) << u32(146) << " bytes\n";
    print_field("allocs", width, indent) << u32(150) << '\n';
    print_field("frees", width, indent) << u32(154) << '\n';
}

std::uint8_t BasicCommandGroup::temperature_channel(const std::string &value) const {
    if (value == "0" || value == "left")
        return 1;
    if (value == "1" || value == "right")
        return 2;
    if (value == "2" || value == "laser")
        return 4;
    if (value == "3" || value == "laser2")
        return 7;
    throw std::invalid_argument("invalid temperature channel: " + value);
}

std::uint8_t BasicCommandGroup::pps_mode(const std::string &value) const {
    if (value == "0" || value == "input")
        return 0;
    if (value == "1" || value == "output")
        return 1;
    throw std::invalid_argument("invalid PPS mode: " + value);
}

std::uint8_t BasicCommandGroup::pps_period(const std::string &value) const {
    if (value == "0" || value == "1s")
        return 0;
    if (value == "1" || value == "1ms")
        return 1;
    if (value == "2" || value == "1us")
        return 2;
    throw std::invalid_argument("invalid PPS period: " + value);
}

void BasicCommandGroup::run_bin(const std::string &path, std::size_t chunk_size,
                               const std::vector<std::uint8_t> &parameters,
                               std::size_t result_capacity, const std::string &output_path) {
    const auto code = read_file(path);
    if (code.empty())
        throw std::invalid_argument("plugin binary cannot be empty");
    if (code.size() > std::numeric_limits<std::uint32_t>::max())
        throw std::invalid_argument("plugin binary exceeds the device size limit");

    constexpr std::size_t d1_payload_overhead = 1U + sizeof(std::uint32_t);
    constexpr std::size_t max_i2c_payload_size = 8187U;
    const auto transfer_limit = std::min(context_.max_control_transfer_size, max_i2c_payload_size);
    if (transfer_limit <= d1_payload_overhead)
        throw std::invalid_argument("control transfer limit is too small for plugin upload");
    if (parameters.size() > transfer_limit - 3U)
        throw std::invalid_argument("plugin parameters exceed transport payload limit");
    const auto response_limit = std::min<std::size_t>(8192U, context_.max_response_payload_size);
    if (response_limit < 4U || result_capacity > response_limit - 4U)
        throw std::invalid_argument("plugin result capacity exceeds transport payload limit");

    const auto max_chunk_size = transfer_limit - d1_payload_overhead;
    if (chunk_size > max_chunk_size)
        throw std::invalid_argument("plugin chunk_size must be in range 1.." + std::to_string(max_chunk_size));
    if (chunk_size == 0U)
        chunk_size = std::min<std::size_t>(1024U, max_chunk_size);

    print_section("plugin-run");
    print_field("path") << path << '\n';
    print_field("size") << code.size() << " bytes\n";
    print_field("chunk_size") << chunk_size << " bytes\n";

    const auto init = execute(GMSL_COMMAND_PERCIPIO_DEBUG,
                              {0xd0, static_cast<std::uint8_t>(code.size() & 0xffU),
                               static_cast<std::uint8_t>((code.size() >> 8U) & 0xffU),
                               static_cast<std::uint8_t>((code.size() >> 16U) & 0xffU),
                               static_cast<std::uint8_t>((code.size() >> 24U) & 0xffU)},
                              false, false);
    if (!init.payload.empty())
        throw std::runtime_error("plugin initialization returned an unexpected payload");
    context_.sequence = static_cast<std::uint8_t>(context_.sequence + 1U);

    const auto started = std::chrono::steady_clock::now();
    for (std::size_t offset = 0; offset < code.size(); offset += chunk_size) {
        const auto count = std::min(chunk_size, code.size() - offset);
        std::vector<std::uint8_t> payload{0xd1};
        append_to(payload, le32(static_cast<std::uint32_t>(offset)));
        payload.insert(payload.end(), code.begin() + static_cast<std::ptrdiff_t>(offset),
                       code.begin() + static_cast<std::ptrdiff_t>(offset + count));
        const auto response = execute(GMSL_COMMAND_PERCIPIO_DEBUG, payload, false, false);
        if (!response.payload.empty())
            throw std::runtime_error("plugin upload returned an unexpected payload");
        context_.sequence = static_cast<std::uint8_t>(context_.sequence + 1U);
        print_transfer_progress(offset + count, code.size(), started);
    }

    std::vector<std::uint8_t> run_payload{0xd2};
    append_to(run_payload, le16(static_cast<std::uint16_t>(result_capacity)));
    append_to(run_payload, parameters);
    const auto response = execute(GMSL_COMMAND_PERCIPIO_DEBUG, run_payload, false, false);
    if (response.payload.size() < sizeof(std::uint32_t) ||
        response.payload.size() - sizeof(std::uint32_t) > result_capacity)
        throw std::runtime_error("plugin execution returned an invalid result payload");

    const auto plugin_status = read_le_u32(response.payload);
    const auto result = std::span<const std::uint8_t>(response.payload).subspan(4U);
    print_section("plugin-result");
    print_field("status") << "0x" << hex(plugin_status, 8) << '\n';
    print_field("size") << result.size() << " bytes\n";
    print_hex_dump(result);
    if (!output_path.empty()) {
        std::ofstream output(output_path, std::ios::binary | std::ios::trunc);
        if (!output)
            throw std::runtime_error("cannot open result file: " + output_path);
        output.write(reinterpret_cast<const char *>(result.data()),
                     static_cast<std::streamsize>(result.size()));
        output.close();
        if (!output)
            throw std::runtime_error("cannot write result file: " + output_path);
    }
    if (plugin_status != 0U)
        throw std::runtime_error("plugin returned non-zero status: 0x" + hex(plugin_status, 8));
}

bool BasicCommandGroup::try_run(std::string_view name_view, const std::vector<std::string> &args) {
    const std::string name(name_view);
    if (name == "probe") {
        require_args(args, 0, "probe takes no arguments");
        const auto data = context_.client.raw_read(0, 6);
        print_probe(data);
        return true;
    }
    if (name == "raw-read") {
        require_args(args, 2, "raw-read requires <reg> <len>");
        const auto length = parse_u32(args[1]);
        if (length == 0 || length > 0xffff)
            throw std::invalid_argument("raw-read length out of range");
        print_section("raw-read");
        print_field("data") << hex_bytes(context_.client.raw_read(parse_byte(args[0]), length)) << '\n';
        return true;
    }
    if (name == "raw-write") {
        if (args.size() < 2)
            throw std::invalid_argument("raw-write requires <reg> <byte...>");
        context_.client.raw_write(parse_byte(args[0]), parse_byte_list(std::span<const std::string>(args).subspan(1)));
        return true;
    }
    if (name == "send") {
        if (args.size() < 1)
            throw std::invalid_argument("send requires <opcode> [payload]");
        execute(parse_byte(args[0]), parse_byte_list(std::span<const std::string>(args).subspan(1)));
        return true;
    }
    if (name == "ping") {
        execute(GMSL_COMMAND_PING, parse_byte_list(std::span<const std::string>(args).subspan(0)));
        return true;
    }
    if (name == "ping-random") {
        require_args(args, 1, name + " requires <size>");
        const auto size = parse_u32(args[0]);
        auto payload = std::vector<std::uint8_t>(size);
        for (auto& byte : payload) {
            byte = static_cast<std::uint8_t>(rand() % 256);
        }
        execute(GMSL_COMMAND_PING, payload);
        return true;
    }
    if (name == "get-status") {
        require_args(args, 0, name + " takes no arguments");
        const auto response = execute(GMSL_COMMAND_GET_STATUS);
        if (response.status == 0)
            print_status(response.payload);
        return true;
    }
    if (name == "mcu-reset") {
        require_args(args, 0, name + " takes no arguments");
        execute(GMSL_COMMAND_MCU_RESET);
        return true;
    }
    if (name == "set-reset") {
        std::uint8_t value = 1;
        require_args(args, 1, name + " requires <0|1>");
        value = parse_binary_value(args[0], name);
        execute(GMSL_COMMAND_SET_TIMER_OUT_RESET, {value});
        return true;
    }
    if (name == "set-pps-mode") {
        require_args(args, 1, "set-pps-mode requires <enable>");
        auto payload = std::vector<std::uint8_t>{parse_binary_value(args[0], name)};
        execute(GMSL_COMMAND_SET_PPS_MODE, payload);
        return true;
    }
    if (name == "get-timestamp") {
        require_args(args, 0, name + " takes no arguments");
        const auto response = execute(GMSL_COMMAND_GET_TIMESTAMP);
        if (response.status != 0)
            return true;
        if (response.payload.size() == 8) {
            print_section("get-timestamp");
            print_field("timestamp_us", 12) << read_le_u64(response.payload) << '\n';
        }
        return true;
    }
    if (name == "set-timestamp") {
        require_args(args, 1, "set-timestamp requires <u64_dec>");
        execute(GMSL_COMMAND_SET_TIMESTAMP, le64(parse_u64(args[0])));
        return true;
    }
    if (name == "time-sync-exchange") {
        require_args(args, 0, name + " takes no arguments");
        const auto response = execute(GMSL_COMMAND_TIME_SYNC_EXCHANGE);
        if (response.status != 0)
            return true;
        if (response.payload.size() != 16)
            throw std::runtime_error("time-sync-exchange response must contain 16 bytes");
        const auto payload = std::span<const std::uint8_t>(response.payload);
        print_section("time-sync-exchange");
        print_field("device_receive_us", 19) << read_le_u64(payload.first(8)) << '\n';
        print_field("device_response_us", 19) << read_le_u64(payload.subspan(8)) << '\n';
        return true;
    }
    if (name == "adjust-timestamp") {
        require_args(args, 1, "adjust-timestamp requires <adjustment_i64_us>");
        execute(GMSL_COMMAND_ADJUST_TIMESTAMP,
                le64(static_cast<std::uint64_t>(parse_i64(args[0]))));
        return true;
    }
    if (name == "smooth-set-timestamp") {
        require_args(args, 1, "smooth-set-timestamp requires <timestamp_u64>");
        execute(GMSL_COMMAND_SMOOTH_ADJUST_TIMESTAMP, le64(parse_u64(args[0])));
        return true;
    }
    if (name == "get-fw-version") {
        require_args(args, 0, name + " takes no arguments");
        const auto response = execute(GMSL_COMMAND_GET_FIRMWARE_VERSION);
        if (response.status != 0)
            return true;
        if (!response.payload.empty()) {
            print_section("get-fw-version");
            print_field("version") << ascii(response.payload) << '\n';
        }
        return true;
    }
    if (name == "imu-read") {
        require_args(args, 1, name + " requires an argument");
        std::uint8_t channel = 0;
        const auto sample_count_value = parse_u32(args[0]);
        if (sample_count_value > 255)
            throw std::invalid_argument("imu sample count out of range");
        channel = static_cast<std::uint8_t>(sample_count_value);
        const auto response = execute(GMSL_COMMAND_IMU_READ_SAMPLES, {channel});
        if (response.status == 0)
            print_imu_samples(response.payload);
        return true;
    }
    if (name == "temp-read") {
        if (args.empty() || args.size() > 2)
            throw std::invalid_argument("temp-read requires <channel> [0|1]");
        std::vector<std::uint8_t> payload{temperature_channel(args[0])};
        if (args.size() == 2)
            payload.push_back(parse_binary_value(args[1], name));
        const auto response = execute(GMSL_COMMAND_TEMP_READ, payload);
        if (response.status == 0) {
            const auto expected_size = (payload.size() == 2 && payload[1] == 1) ? 6U : 2U;
            if (response.payload.size() != expected_size)
                throw std::runtime_error("temp-read response has invalid length");
            print_section("temperature");
            print_field("centi_deg_c") << read_le_s16(response.payload, 0) << '\n';
            if (expected_size == 6U) {
                print_field("min_centi_deg_c") << read_le_s16(response.payload, 2) << '\n';
                print_field("max_centi_deg_c") << read_le_s16(response.payload, 4) << '\n';
            }
        }
        return true;
    }
    if (name == "set-auto-userset-slot") {
        require_args(args, 1, name + " requires <slot>");
        execute(GMSL_COMMAND_SET_AUTO_USERSET_SLOT, {userset_slot(args[0])});
        return true;
    }
    if (name == "get-auto-userset-slot") {
        require_args(args, 0, name + " takes no arguments");
        const auto response = execute(GMSL_COMMAND_GET_AUTO_USERSET_SLOT);
        if (response.status != 0)
            return true;
        if (response.payload.size() == 1) {
            print_section("get-auto-userset-slot");
            print_field("auto_slot") << static_cast<unsigned>(response.payload[0]) << '\n';
        }
        return true;
    }
    if (name == "apply-userset") {
        require_args(args, 1, name + " requires <slot>");
        const auto response = execute(GMSL_COMMAND_APPLY_USERSET, {userset_slot(args[0])});
        if (response.status == 0 && response.payload.size() == 1) {
            print_section("apply-userset");
            print_field("slot") << static_cast<unsigned>(response.payload[0]) << '\n';
        }
        return true;
    }
    if (name == "low-power-mode") {
        std::uint8_t value = 1;
        if (!args.empty()) {
            require_args(args, 1, name + " requires <0|1>");
            value = parse_binary_value(args[0], name);
        }
        execute(GMSL_COMMAND_LOW_POWER_MODE, {value});
        return true;
    }
    if (name == "isp-get-version") {
        require_args(args, 0, name + " takes no arguments");
        const auto response = execute(GMSL_COMMAND_ISP_GET_VERSION);
        if (response.status != 0)
            return true;
        if (!response.payload.empty()) {
            const auto version = parse_isp_version(response.payload);
            print_section("isp-get-version");
            print_field("version") << version.current << '\n';
            if (!version.expected.empty())
                print_field("expected_version") << version.expected << '\n';
        }
        return true;
    }
    if (name == "get-hw-info") {
        require_args(args, 0, "get-hw-info takes no arguments");
        auto payload = camera_serial_request();
        auto response = execute(GMSL_COMMAND_GIGE_CAM_READ_REGISTER, payload,false,false);
        if (response.status != 0)
            throw std::runtime_error("SN read failed");
        std::string sn = ascii(response.payload);
        payload.clear();
        append_to(payload, le32(0x68));
        append_to(payload, le16(128));
        response = execute(GMSL_COMMAND_GIGE_CAM_READ_REGISTER, payload,false,false);
        if (response.status != 0)
            throw std::runtime_error("ModelName read failed");
        std::string modelName = ascii(response.payload);
        payload.clear();
        append_to(payload, le32(0x1100108));
        append_to(payload, le16(128));
        response = execute(GMSL_COMMAND_GIGE_CAM_READ_REGISTER, payload,false,false);
        if (response.status != 0)
            throw std::runtime_error("HardWareModel read failed");
        std::string hardWareModel = ascii(response.payload);
        payload.clear();
        append_to(payload, le32(0x1100008));
        append_to(payload, le16(128));
        response = execute(GMSL_COMMAND_GIGE_CAM_READ_REGISTER, payload,false,false);
        if (response.status != 0)
            throw std::runtime_error("HardwareVersion read failed");
        std::string hardwareVersion = ascii(response.payload);
        payload.clear();
        append_to(payload, le32(0x1101130));
        append_to(payload, le16(4));
        response = execute(GMSL_COMMAND_GIGE_CAM_READ_REGISTER, payload,false,false);
        if (response.status != 0)
            throw std::runtime_error("ErrCode read failed");
        uint32_t errcode = read_le_u32(response.payload, 0);
        response = execute(GMSL_COMMAND_GET_FIRMWARE_VERSION,{},false,false);
        if (response.status != 0)
            throw std::runtime_error("Firmware version read failed");
        std::string firmwareVersion = ascii(response.payload);
        print_section("get-hw-info");
        print_field("SN", 18) << sn << '\n';
        print_field("ModelName", 18) << modelName << '\n';
        print_field("HardWareModel", 18) << hardWareModel << '\n';
        print_field("HardWareVersion", 18) << hardwareVersion << '\n';
        print_field("FirmwareVersion", 18) << firmwareVersion << '\n';
        print_field("ErrCode", 18) << "0x" << std::hex << errcode << std::dec << '\n';
        const auto isp_response = context_.client.command(context_.sequence, GMSL_COMMAND_ISP_GET_VERSION);
        if (isp_response.status == APP_ERROR_PROTOCOL_BAD_COMMAND ||
            isp_response.status == APP_ERROR_ISP_NOT_READY ||
            isp_response.status == APP_ERROR_ISP_NOT_IMPLEMENTED) {
            print_field("ISPVersion", 18) << "unavailable (" << format_status(isp_response.status) << ")\n";
        } else if (isp_response.status != APP_ERROR_OK) {
            throw std::runtime_error("ISP version read failed: " + format_status(isp_response.status));
        } else {
            const auto version = parse_isp_version(isp_response.payload);
            print_field("ISPVersion", 18) << (version.current.empty() ? "unavailable" : version.current) << '\n';
            if (!version.expected.empty())
                print_field("ISPExpectedVersion", 18) << version.expected << '\n';
        }
        return true;
    }
    if (name == "percipio-debug-unlock" || name == "percipio-debug-lock") {
        const bool unlock = name == "percipio-debug-unlock";
        require_args(args, unlock ? 1U : 0U,
                     unlock ? "percipio-debug-unlock requires <password32>"
                            : "percipio-debug-lock takes no arguments");
        auto payload = std::vector<std::uint8_t>{0xff};
        if (unlock)
            append_to(payload, le32(parse_u32(args[0])));
        const auto response = execute(GMSL_COMMAND_PERCIPIO_DEBUG, payload, true, false);
        print_response(response);
        return true;
    }
    if (name == "percipio-debug") {
        if (args.empty())
            throw std::invalid_argument("percipio-debug requires <op>");
        execute(GMSL_COMMAND_PERCIPIO_DEBUG, parse_byte_list(args));
        return true;
    }
    if (name == "percipio-debug-read32" || name == "percipio-debug-write32") {
        const auto count = name == "percipio-debug-read32" ? 1U : 2U;
        require_args(args, count, name + " arguments invalid");
        auto payload = std::vector<std::uint8_t>{static_cast<std::uint8_t>(count)};
        append_to(payload, le32(parse_u32(args[0])));
        if (count == 2)
            append_to(payload, le32(parse_u32(args[1])));
        const auto response = execute(GMSL_COMMAND_PERCIPIO_DEBUG, payload, false, false);
        if (count == 2) {
            print_section("percipio-debug-write32");
            print_field("status") << static_cast<unsigned>(response.status) << '\n';
        } else {
            print_section("percipio-debug-read32");
            print_field("value") << read_le_u32(response.payload, 0) << '\n';
        }
        return true;
    }
    if (name == "percipio-debug-sleep-ms") {
        require_args(args, 1, "percipio-debug-sleep-ms requires <ms>");
        const auto ms = parse_u32(args[0]);
        auto payload = std::vector<std::uint8_t>{0x03};
        append_to(payload, le32(ms));
        execute(GMSL_COMMAND_PERCIPIO_DEBUG, payload);
        return true;
    }
    if (name == "percipio-debug-status-log") {
        require_args(args, 1, "percipio-debug-status-log requires <0|1>");
        execute(GMSL_COMMAND_PERCIPIO_DEBUG, {0xc0, parse_binary_value(args[0], name)});
        return true;
    }
    if (name == "percipio-debug-run-bin") {
        if (args.empty())
            throw std::invalid_argument("percipio-debug-run-bin requires <bin_file> [chunk_size] [options]");
        std::size_t index = 1U;
        std::size_t chunk_size = 0U;
        if (index < args.size() && !args[index].starts_with("--")) {
            chunk_size = parse_u32(args[index++]);
            if (chunk_size == 0U)
                throw std::invalid_argument("plugin chunk_size must be greater than zero");
        }
        std::vector<std::uint8_t> parameters;
        const auto response_limit = std::min<std::size_t>(8192U, context_.max_response_payload_size);
        std::size_t result_capacity = response_limit >= 4U ? response_limit - 4U : 0U;
        std::string output_path;
        while (index < args.size()) {
            const auto option = args[index++];
            if (index == args.size())
                throw std::invalid_argument("missing value for " + option);
            const auto &value = args[index++];
            if (option == "--args-file")
                parameters = read_file(value);
            else if (option == "--result-size")
                result_capacity = parse_u32(value);
            else if (option == "--out")
                output_path = value;
            else
                throw std::invalid_argument("unknown plugin option: " + option);
        }
        run_bin(args[0], chunk_size, parameters, result_capacity, output_path);
        return true;
    }
    return false;
}

} // namespace gm86x::detail
