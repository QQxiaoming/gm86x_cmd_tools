#pragma once
#include "i2c_transport.hpp"
#include <chrono>
#include <cstdint>
#include <functional>
#include <optional>
#include <ostream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace gm86x {
struct RequestTiming {
    std::chrono::milliseconds send{};
    std::chrono::milliseconds ready_wait{};
    std::chrono::milliseconds response{};
    std::chrono::milliseconds total{};
};

struct Response {
    std::uint8_t sequence;
    std::uint8_t opcode;
    std::uint8_t status;
    std::vector<std::uint8_t> payload;
    RequestTiming timing{};
};

class ProtocolClient {
  public:
    explicit ProtocolClient(I2cTransport &transport);
    void set_polling(std::size_t retries, std::chrono::microseconds interval);
    void set_wait_state(bool enabled);
    std::uint8_t read_boot_mode();
    void send(std::uint8_t sequence, std::uint8_t opcode, const std::vector<std::uint8_t> &payload);
    Response receive();
    Response command(std::uint8_t sequence, std::uint8_t opcode, const std::vector<std::uint8_t> &payload = {});
    std::vector<std::uint8_t> raw_read(std::uint8_t reg, std::size_t length);
    void raw_write(std::uint8_t reg, const std::vector<std::uint8_t> &data);

  private:
    const std::uint8_t request_reg = 0x10, response_reg = 0x60, ready_reg = 0x66, ready = 0x5a;
    I2cTransport &transport_;
    std::chrono::steady_clock::time_point request_started_;
    std::chrono::steady_clock::time_point request_sent_;
    std::chrono::steady_clock::time_point response_ready_;
    std::size_t poll_retries_ = 1000;
    std::chrono::microseconds poll_interval_ = std::chrono::milliseconds(5);
    bool wait_state_ = false;
};

void print_boot_mode_notice(ProtocolClient &client, std::ostream &output);
std::string status_name(std::uint8_t status);
std::string format_status(std::uint8_t status);
std::string format_status_result(std::int32_t result);

std::vector<std::uint8_t> camera_serial_request();
void set_camera_serial_option(std::optional<std::string> &serial, const std::string &value);
std::string read_camera_serial(ProtocolClient &client, std::uint8_t sequence);
struct CameraCandidate {
    std::string label;
    std::vector<std::pair<std::string, std::string>> details;
};
struct CameraDeviceInfo {
    CameraCandidate candidate;
    std::string serial;
    std::string error;
};
std::vector<CameraDeviceInfo> scan_camera_devices(const std::vector<CameraCandidate> &candidates,
                                                 const std::function<std::string(std::size_t)> &read_serial);
bool print_camera_devices(std::ostream &output, const std::vector<CameraDeviceInfo> &devices);
std::size_t select_camera_by_serial(const std::vector<CameraCandidate> &candidates,
                                    std::string_view serial,
                                    const std::function<std::string(std::size_t)> &read_serial);
void verify_camera_serial(ProtocolClient &client, std::uint8_t sequence, std::string_view expected);

} // namespace gm86x