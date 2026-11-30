#include "protocol.hpp"
#include "app_error.h"
#include "bytes.hpp"
#include <algorithm>
#include <iomanip>
#include <iostream>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <thread>
#include <utility>

namespace gm86x {

ProtocolClient::ProtocolClient(I2cTransport &transport) : transport_(transport) {
}

void ProtocolClient::set_polling(std::size_t retries, std::chrono::microseconds interval) {
    if (retries == 0 || interval.count() < 0)
        throw std::invalid_argument("invalid polling configuration");
    poll_retries_ = retries;
    poll_interval_ = interval;
}

void ProtocolClient::set_wait_state(bool enabled) {
    constexpr std::uint8_t flags_reg = 0x02, wait_state_reg = 0x07, wait_state_supported = 1U << 4;
    const auto flags = transport_.read(flags_reg, 1);
    if (flags.size() != 1)
        throw std::runtime_error("short DEVICE_FLAGS read");
    if ((flags[0] & wait_state_supported) == 0)
        throw std::runtime_error("device does not advertise I2C wait-state support");
    const std::uint8_t value = enabled ? 1 : 0;
    transport_.write(wait_state_reg, {value});
    const auto state = transport_.read(wait_state_reg, 1);
    if (state.size() != 1 || state[0] != value)
        throw std::runtime_error("failed to confirm I2C wait state; device setting may have changed");
    wait_state_ = enabled;
}

std::uint8_t ProtocolClient::read_boot_mode() {
    const auto mode = transport_.read(0x06, 1);
    if (mode.size() != 1)
        throw std::runtime_error("short BOOT_MODE read");
    return mode[0];
}

void print_boot_mode_notice(ProtocolClient &client, std::ostream &output) {
    const auto mode = client.read_boot_mode();
    if (mode == 1)
        output << "WARNING: device is in BOOT (recovery) mode; only limited commands are available\n";
    else if (mode != 0)
        output << "WARNING: unknown device BOOT_MODE value " << static_cast<unsigned>(mode) << '\n';
}

void ProtocolClient::send(std::uint8_t sequence, std::uint8_t opcode, const std::vector<std::uint8_t> &payload) {
    constexpr std::size_t max_payload_size = 8187;
    if (payload.size() > max_payload_size)
        throw std::invalid_argument("payload exceeds Linux I2C message limit of 8187 bytes");
    std::vector<std::uint8_t> frame{sequence, opcode};
    append_le_u16(frame, static_cast<std::uint16_t>(payload.size()));
    frame.insert(frame.end(), payload.begin(), payload.end());
    request_started_ = std::chrono::steady_clock::now();
    transport_.write(request_reg, frame);
    request_sent_ = std::chrono::steady_clock::now();
}

Response ProtocolClient::receive() {
    if (!wait_state_) {
        for (std::size_t attempt = 0; attempt < poll_retries_; ++attempt) {
            if (transport_.read(ready_reg, 1).at(0) == ready)
                break;
            if (attempt + 1 == poll_retries_)
                throw std::runtime_error("response timeout after " + std::to_string(poll_retries_) + " polls");
            std::this_thread::sleep_for(poll_interval_);
        }
        response_ready_ = std::chrono::steady_clock::now();
    }
    const auto header = transport_.read(response_reg, 5);
    if (header.size() != 5)
        throw std::runtime_error("short response header");
    if (wait_state_)
        response_ready_ = std::chrono::steady_clock::now();
    const auto length = read_le_u16(header, 3);
    constexpr std::size_t max_response_payload_size = 8192;
    if (length > max_response_payload_size)
        throw std::runtime_error("invalid response payload length " + std::to_string(length) +
                                 " (maximum 8192); response header may be corrupted or the I2C link may have timed out");
    auto payload = length ? transport_.read(0x65, length) : std::vector<std::uint8_t>{};
    if (payload.size() != length)
        throw std::runtime_error("short response payload");
    const auto response_finished = std::chrono::steady_clock::now();
    transport_.write(ready_reg, {0});
    const auto elapsed = [](auto begin, auto end) {
        return std::chrono::duration_cast<std::chrono::milliseconds>(end - begin);
    };
    return {header[0],
            header[1],
            header[2],
            std::move(payload),
            {elapsed(request_started_, request_sent_), elapsed(request_sent_, response_ready_),
             elapsed(response_ready_, response_finished), elapsed(request_started_, response_finished)}};
}

Response ProtocolClient::command(std::uint8_t sequence, std::uint8_t opcode, const std::vector<std::uint8_t> &payload) {
    send(sequence, opcode, payload);
    constexpr std::size_t max_attempts = 3;
    std::ostringstream mismatch_details;
    for (std::size_t attempt = 1; attempt <= max_attempts; ++attempt) {
        auto response = receive();
        if (response.sequence == sequence && response.opcode == opcode)
            return response;

        if (attempt > 1)
            mismatch_details << "; ";
        mismatch_details << "attempt " << attempt << ": sequence=0x" << std::hex << std::setw(2)
                         << std::setfill('0') << static_cast<unsigned>(response.sequence) << ", opcode=0x"
                         << std::setw(2) << static_cast<unsigned>(response.opcode);
    }

    std::ostringstream error;
    error << "response sequence/opcode mismatch after " << max_attempts << " attempts: expected sequence=0x"
          << std::hex << std::setw(2) << std::setfill('0') << static_cast<unsigned>(sequence) << ", opcode=0x"
          << std::setw(2) << static_cast<unsigned>(opcode) << "; received " << mismatch_details.str();
    throw std::runtime_error(error.str());
}

std::vector<std::uint8_t> ProtocolClient::raw_read(std::uint8_t reg, std::size_t length) {
    return transport_.read(reg, length);
}

std::vector<std::uint8_t> camera_serial_request() {
    auto payload = le32(0xd8);
    append_to(payload, le16(128));
    return payload;
}

void set_camera_serial_option(std::optional<std::string> &serial, const std::string &value) {
    if (serial)
        throw std::invalid_argument("--sn may only be specified once");
    if (value.empty() || value == "--sn")
        throw std::invalid_argument("--sn requires a non-empty camera serial number");
    serial = value;
}

std::string read_camera_serial(ProtocolClient &client, std::uint8_t sequence) {
    const auto mode = client.read_boot_mode();
    if (mode != 0 && mode != 1)
        throw std::runtime_error("unknown device BOOT_MODE value " + std::to_string(mode));
    const auto response = client.command(sequence, 0x2e, camera_serial_request());
    if (response.status != 0)
        throw std::runtime_error(std::string("camera serial read failed: ") + format_status(response.status));
    if (response.payload.size() != 128)
        throw std::runtime_error("camera serial read returned an invalid payload length");
    for (const auto byte : response.payload) {
        if (byte == 0)
            break;
        if (byte < 32 || byte > 126)
            throw std::runtime_error("camera serial contains non-printable characters");
    }
    return ascii(response.payload);
}

std::vector<CameraDeviceInfo> scan_camera_devices(const std::vector<CameraCandidate> &candidates,
                                                 const std::function<std::string(std::size_t)> &read_serial) {
    std::vector<CameraDeviceInfo> devices;
    devices.reserve(candidates.size());
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        CameraDeviceInfo device{candidates[i], {}, {}};
        try {
            device.serial = read_serial(i);
        } catch (const std::exception &error) {
            device.error = *error.what() ? error.what() : "unknown error";
        }
        devices.push_back(std::move(device));
    }
    return devices;
}

bool print_camera_devices(std::ostream &output, const std::vector<CameraDeviceInfo> &devices) {
    if (devices.empty()) {
        output << "No devices found.\n";
        return true;
    }
    output << "Devices (" << devices.size() << "):\n";
    bool success = true;
    for (std::size_t i = 0; i < devices.size(); ++i) {
        const auto &device = devices[i];
        const bool last = i + 1 == devices.size();
        const char *indent = last ? "    " : "|   ";
        output << (last ? "`-- " : "|-- ") << device.candidate.label << '\n';
        for (const auto &[name, value] : device.candidate.details)
            output << indent << "|-- " << name << ": " << value << '\n';
        if (!device.error.empty()) {
            output << indent << "|-- SN: <unavailable>\n"
                   << indent << "`-- Error: " << device.error << '\n';
            success = false;
        } else {
            output << indent << "`-- SN: " << (device.serial.empty() ? "<empty>" : device.serial) << '\n';
        }
    }
    return success;
}

std::size_t select_camera_by_serial(const std::vector<CameraCandidate> &candidates,
                                    std::string_view serial,
                                    const std::function<std::string(std::size_t)> &read_serial) {
    if (serial.empty())
        throw std::invalid_argument("--sn requires a non-empty camera serial number");
    const auto devices = scan_camera_devices(candidates, read_serial);
    for (const auto &device : devices) {
        if (!device.error.empty()) {
            print_camera_devices(std::cerr, devices);
            throw std::runtime_error("cannot read camera serial from " + device.candidate.label + ": " + device.error);
        }
    }
    std::optional<std::size_t> match;
    for (std::size_t i = 0; i < devices.size(); ++i) {
        if (devices[i].serial != serial)
            continue;
        if (match)
            throw std::runtime_error("multiple devices match camera serial: " + std::string(serial));
        match = i;
    }
    if (!match) {
        print_camera_devices(std::cerr, devices);
        throw std::runtime_error("no device matches camera serial: " + std::string(serial));
    }
    return *match;
}

void verify_camera_serial(ProtocolClient &client, std::uint8_t sequence, std::string_view expected) {
    if (read_camera_serial(client, sequence) != expected)
        throw std::runtime_error("camera serial changed before command execution");
}

void ProtocolClient::raw_write(std::uint8_t reg, const std::vector<std::uint8_t> &data) {
    transport_.write(reg, data);
}

std::string status_name(std::uint8_t status) {
    if (status == APP_ERROR_OK)
        return "OK";
    static constexpr const char *modules[] = {
        nullptr, "PROTOCOL", "I2C", "ISP", "DE100", "POSTPROCESSOR",
        "IMU", "TEMPERATURE", "FLASH", "GIGE", "UPDATE", "DEVICE"
    };
    static constexpr const char *reasons[] = {
        nullptr, "ERROR", "INVALID_PARAM", "TIMEOUT", "NOT_READY", "NOT_IMPLEMENTED",
        "BUSY", "OUT_OF_RANGE", "DENIED", "STATE_CONFLICT", "BAD_LENGTH", "BAD_COMMAND",
        "PROTOCOL_ERROR", "NO_RESOURCE", "BUFFER_TOO_SMALL", "VERIFICATION_FAILED"
    };
    static constexpr const char *i2c[] = {"NACK", "OVR", "ARLO", "BERR"};
    static constexpr const char *flash[] = {"NEEDS_ERASE", "ERASE_FAILED", "PROGRAM_FAILED", "WRITE_PROTECTED"};
    const auto module = static_cast<std::size_t>(status >> 4);
    const auto reason = status & 0x0f;
    if (module == 0 || module >= sizeof(modules) / sizeof(modules[0]) || reason == 0)
        return "UNKNOWN";
    const char *name = reasons[reason];
    if (reason >= 8 && reason <= 11) {
        if (module == 2)
            name = i2c[reason - 8];
        else if (module == 8)
            name = flash[reason - 8];
    }
    return std::string(modules[module]) + "_" + name;
}

std::string format_status(std::uint8_t status) {
    std::ostringstream result;
    result << "0x" << std::uppercase << std::hex << std::setw(2) << std::setfill('0')
           << static_cast<unsigned>(status) << " (" << status_name(status) << ")";
    return result.str();
}

std::string format_status_result(std::int32_t result) {
    const auto magnitude = result < 0 ? -static_cast<std::int64_t>(result) : result;
    if (magnitude > 255)
        return std::to_string(result) + " (UNKNOWN)";
    return std::to_string(result) + " [" + format_status(static_cast<std::uint8_t>(magnitude)) + "]";
}

} // namespace gm86x