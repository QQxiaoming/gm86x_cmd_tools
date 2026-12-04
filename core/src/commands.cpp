#include "commands.hpp"

#include "bytes.hpp"
#include "regaddr_lookup.hpp"

#include "commands/basic_commands.hpp"
#include "commands/gige_commands.hpp"
#include "commands/partition_commands.hpp"
#include "commands/post_processor_commands.hpp"
#include "commands/register_commands.hpp"

#include <iostream>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iterator>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace gm86x {

void CommandGroup::print_section(std::string_view name, int indent) {
    std::cout << std::string(static_cast<std::size_t>(indent), ' ') << '[' << name << "]\n";
}

std::ostream &CommandGroup::print_field(std::string_view key, int width, int indent) {
    std::cout << std::string(static_cast<std::size_t>(indent), ' ') << std::left
              << std::setw(width) << key << std::right << " : ";
    return std::cout;
}

std::string CommandGroup::hex(std::uint64_t value, int digits) {
    std::ostringstream output;
    output << std::uppercase << std::hex << std::setw(digits) << std::setfill('0') << value;
    return output.str();
}

const char *CommandGroup::opcode_name(std::uint8_t opcode) {
    switch (opcode) {
    case GMSL_COMMAND_PING:
        return "PING";
    case GMSL_COMMAND_GET_STATUS:
        return "GET_STATUS";
    case GMSL_COMMAND_MCU_RESET:
        return "MCU_RESET";
    case GMSL_COMMAND_SET_TIMER_OUT_RESET:
        return "SET_TIMER_OUT_RESET";
    case GMSL_COMMAND_SET_PPS_MODE:
        return "SET_PPS_MODE";
    case GMSL_COMMAND_GET_TIMESTAMP:
        return "GET_TIMESTAMP";
    case GMSL_COMMAND_SET_TIMESTAMP:
        return "SET_TIMESTAMP";
    case GMSL_COMMAND_GET_FIRMWARE_VERSION:
        return "GET_FIRMWARE_VERSION";
    case GMSL_COMMAND_TIME_SYNC_EXCHANGE:
        return "TIME_SYNC_EXCHANGE";
    case GMSL_COMMAND_ADJUST_TIMESTAMP:
        return "ADJUST_TIMESTAMP";
    case GMSL_COMMAND_SMOOTH_ADJUST_TIMESTAMP:
        return "SMOOTH_ADJUST_TIMESTAMP";
    case GMSL_COMMAND_DE100_READ_REGISTER:
        return "DE100_READ_REGISTER";
    case GMSL_COMMAND_DE100_WRITE_REGISTER:
        return "DE100_WRITE_REGISTER";
    case GMSL_COMMAND_DE100_SUBSNR_READ_REGISTER:
        return "DE100_SUBSNR_READ_REGISTER";
    case GMSL_COMMAND_DE100_SUBSNR_WRITE_REGISTER:
        return "DE100_SUBSNR_WRITE_REGISTER";
    case GMSL_COMMAND_ISP_READ_REGISTER:
        return "ISP_READ_REGISTER";
    case GMSL_COMMAND_ISP_WRITE_REGISTER:
        return "ISP_WRITE_REGISTER";
    case GMSL_COMMAND_IMU_READ_SAMPLES:
        return "IMU_READ_SAMPLES";
    case GMSL_COMMAND_TEMP_READ:
        return "TEMP_READ";
    case GMSL_COMMAND_SET_AUTO_USERSET_SLOT:
        return "SET_AUTO_USERSET_SLOT";
    case GMSL_COMMAND_UPDATE_SYS_FIRMWARE:
        return "UPDATE_SYS_FIRMWARE";
    case GMSL_COMMAND_UPDATE_CFG_PARTITION:
        return "UPDATE_CFG_PARTITION";
    case GMSL_COMMAND_UPDATE_CALIB_PARTITION:
        return "UPDATE_CALIB_PARTITION";
    case GMSL_COMMAND_UPDATE_USERSET_PARTITION:
        return "UPDATE_USERSET_PARTITION";
    case GMSL_COMMAND_UPDATE_USERDATA_PARTITION:
        return "UPDATE_USERDATA_PARTITION";
    case GMSL_COMMAND_GIGE_CAM_READ_REGISTER:
        return "GIGE_CAM_READ_REGISTER";
    case GMSL_COMMAND_GIGE_CAM_WRITE_REGISTER:
        return "GIGE_CAM_WRITE_REGISTER";
    case GMSL_COMMAND_UPDATE_BOOT_FIRMWARE:
        return "UPDATE_BOOT_FIRMWARE";
    case GMSL_COMMAND_READ_CALIB_PARTITION:
        return "READ_CALIB_PARTITION";
    case GMSL_COMMAND_ERASE_USERSET_PARTITION:
        return "ERASE_USERSET_PARTITION";
    case GMSL_COMMAND_ERASE_CALIB_PARTITION:
        return "ERASE_CALIB_PARTITION";
    case GMSL_COMMAND_FORMAT_USER_DATA_DEFAULT:
        return "FORMAT_USER_DATA_DEFAULT";
    case GMSL_COMMAND_READ_USERSET_PARTITION:
        return "READ_USERSET_PARTITION";
    case GMSL_COMMAND_GET_AUTO_USERSET_SLOT:
        return "GET_AUTO_USERSET_SLOT";
    case GMSL_COMMAND_GIGE_CAM_GET_ACCESS_MAP:
        return "GIGE_CAM_GET_ACCESS_MAP";
    case GMSL_COMMAND_GIGE_CAM_GET_LONG_ACK_TIME_MAP:
        return "GIGE_CAM_GET_LONG_ACK_TIME_MAP";
    case GMSL_COMMAND_APPLY_USERSET:
        return "APPLY_USERSET";
    case GMSL_COMMAND_LOW_POWER_MODE:
        return "LOW_POWER_MODE";
    case GMSL_COMMAND_ISP_GET_VERSION:
        return "ISP_GET_VERSION";
    case GMSL_COMMAND_ISP_READ_SUBSENSOR_REGISTER:
        return "ISP_READ_SUBSENSOR_REGISTER";
    case GMSL_COMMAND_ISP_WRITE_SUBSENSOR_REGISTER:
        return "ISP_WRITE_SUBSENSOR_REGISTER";
    case GMSL_COMMAND_POST_PROCESSOR_RAW_WRITE:
        return "POST_PROCESSOR_RAW_WRITE";
    case GMSL_COMMAND_POST_PROCESSOR_RAW_READ:
        return "POST_PROCESSOR_RAW_READ";
    case GMSL_COMMAND_POST_PROCESSOR_HW_RAW_WRITE:
        return "POST_PROCESSOR_HW_RAW_WRITE";
    case GMSL_COMMAND_POST_PROCESSOR_HW_RAW_READ:
        return "POST_PROCESSOR_HW_RAW_READ";
    case GMSL_COMMAND_PERCIPIO_DEBUG:
        return "PERCIPIO_DEBUG";
    case GMSL_COMMAND_ISP_FLASH_UPDATE:
        return "ISP_FLASH_UPDATE";
    case GMSL_COMMAND_GIGE_CAM_REGISTER_BATCH:
        return "GIGE_CAM_REGISTER_BATCH";
    case GMSL_COMMAND_DE100_AE_DUMP:
        return "DE100_AE_DUMP";
    default:
        return "UNKNOWN";
    }
}

void CommandGroup::print_hex_dump(std::span<const std::uint8_t> data, size_t left_space) {
    constexpr std::size_t group_size = 8;
    constexpr std::size_t bytes_per_line = 16;
    const auto continuation = std::string(static_cast<std::size_t>(field_indent + field_key_width + 3), ' ');
    for (std::size_t offset = 0; offset < data.size(); offset += bytes_per_line) {
        const auto line = data.subspan(offset, std::min(bytes_per_line, data.size() - offset));
        if (left_space > 0)
            std::cout << std::string(left_space, ' ');
        if (offset == 0)
            print_field("data");
        else
            std::cout << continuation;
        std::cout << hex(offset, 4) << "  ";
        std::string gutter;
        for (std::size_t index = 0; index < bytes_per_line; ++index) {
            if (index == group_size)
                std::cout << ' ';
            if (index >= line.size()) {
                std::cout << "   ";
                continue;
            }
            std::cout << hex(line[index], 2) << ' ';
            gutter += line[index] >= 32 && line[index] <= 126 ? static_cast<char>(line[index]) : '.';
        }
        std::cout << " |" << gutter << "|\n";
    }
}

void CommandGroup::require_args(const std::vector<std::string> &args, std::size_t count, const std::string &usage) {
    if (args.size() != count)
        throw std::invalid_argument(usage);
}

std::uint8_t CommandGroup::userset_slot(const std::string &raw) {
    const auto value = parse_u32(raw);
    if (value > 128)
        throw std::invalid_argument("userset slot out of range: " + raw);
    return static_cast<std::uint8_t>(value);
}

std::vector<std::uint8_t> CommandGroup::read_file(const std::string &path) {
    std::ifstream input(path, std::ios::binary);
    if (!input)
        throw std::runtime_error("cannot open file: " + path);
    std::vector<std::uint8_t> data{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
    if (input.bad())
        throw std::runtime_error("cannot read file: " + path);
    return data;
}

void CommandGroup::print_timing(const RequestTiming &timing) const {
    print_section("timing");
    print_field("send") << timing.send.count() << " ms\n";
    print_field("ready_wait") << timing.ready_wait.count() << " ms\n";
    print_field("response") << timing.response.count() << " ms\n";
    print_field("total") << timing.total.count() << " ms\n";
}

void CommandGroup::print_command(std::uint8_t sequence, std::uint8_t opcode,
                                 std::span<const std::uint8_t> payload) const {
    print_section("request");
    print_field("sequence") << "0x" << hex(sequence, 2) << '\n';
    print_field("opcode") << "0x" << hex(opcode, 2) << " (" << opcode_name(opcode) << ")\n";
    print_field("payload") << payload.size() << " bytes\n";
    if ((opcode == GMSL_COMMAND_GIGE_CAM_READ_REGISTER
         || opcode == GMSL_COMMAND_GIGE_CAM_WRITE_REGISTER)
        && payload.size() >= 6) {
        print_field("addr") << regaddr_label(read_le_u32(payload)) << '\n';
        const auto size = static_cast<unsigned>(read_le_u16(payload, 4));
        print_field("reg_size") << size << " bytes\n";
    }
    if (opcode == GMSL_COMMAND_PERCIPIO_DEBUG && !payload.empty() && payload[0] == 0xfe)
        print_field("data") << "<redacted>\n";
    else
        print_hex_dump(payload);
}

void CommandGroup::print_response(const Response &response) const {
    print_section("response");
    print_field("sequence") << "0x" << hex(response.sequence, 2) << '\n';
    print_field("opcode") << "0x" << hex(response.opcode, 2) << " (" << opcode_name(response.opcode) << ")\n";
    print_field("status") << "0x" << hex(response.status, 2) << " (" << status_name(response.status) << ")\n";
    print_field("payload") << response.payload.size() << " bytes\n";
    print_hex_dump(response.payload);
}

Response CommandGroup::execute(std::uint8_t opcode, const std::vector<std::uint8_t> &payload,
                               bool print_timing_enabled, bool print_verbose) {
    if (print_verbose)
        print_command(context_.sequence, opcode, payload);
    const auto response = context_.client.command(context_.sequence, opcode, payload);
    if (print_verbose)
        print_response(response);
    if (print_timing_enabled)
        print_timing(response.timing);
    if (response.status != 0) {
        throw std::runtime_error(std::string("command ") + opcode_name(opcode) + " failed: status 0x" +
                                 hex(response.status, 2) + " (" + status_name(response.status) + ")");
    }
    return response;
}

void CommandGroup::print_transfer_progress(std::size_t completed, std::size_t total,
                                           std::chrono::steady_clock::time_point started) const {
    constexpr std::size_t width = 28;
    const auto fraction = total ? static_cast<double>(completed) / total : 1.0;
    const auto filled = std::min(width, static_cast<std::size_t>(fraction * width));
    const auto elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    const auto elapsed_seconds = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::steady_clock::now() - started).count();
    const auto hours = elapsed_seconds / 3600;
    const auto minutes = (elapsed_seconds % 3600) / 60;
    const auto seconds = elapsed_seconds % 60;
    std::ostringstream elapsed_time;
    elapsed_time << std::setfill('0') << std::setw(2) << hours << ':'
                 << std::setw(2) << minutes << ':' << std::setw(2) << seconds;
    const auto average_rate = elapsed > 0 ? completed / elapsed / 1000.0 : 0.0;
    std::cout << "\r\033[K  progress    : [" << std::string(filled, '=') << std::string(width - filled, ' ') << "] "
              << std::fixed << std::setprecision(2) << std::setw(6) << fraction * 100.0 << "% (" << completed << '/'
              << total << " bytes) avg=" << average_rate << "kB/s elapsed=" << elapsed_time.str()
              << std::flush;
    if (completed == total)
        std::cout << '\n';
}

CommandDispatcher::CommandDispatcher(CommandContext &context) : context_(context) {
    register_group(std::make_unique<detail::BasicCommandGroup>(context));
#ifndef GM86X_UPGRADE_ONLY
    register_group(std::make_unique<detail::PostProcessorCommandGroup>(context));
    register_group(std::make_unique<detail::GigeCommandGroup>(context));
    register_group(std::make_unique<detail::RegisterCommandGroup>(context));
#endif
    register_group(std::make_unique<detail::PartitionCommandGroup>(context));
}

void CommandDispatcher::register_group(std::unique_ptr<CommandGroup> group) {
    groups_.push_back(std::move(group));
}

int CommandDispatcher::run(std::string_view name, const std::vector<std::string> &args) {
    validate_command(name);
    for (const auto &group : groups_) {
        if (group->try_run(name, args))
            return 0;
    }
    throw std::invalid_argument("unknown command: " + std::string(name));
}

void CommandDispatcher::validate_command(std::string_view name) {
#ifdef GM86X_UPGRADE_ONLY
    constexpr std::string_view allowed[] = {
        "low-power-mode", "update-sys-file", "update-cfg-file", "update-boot-file",
        "erase-calib", "format-userdata", "erase-userset", "mcu-reset",
        "read-sn", "get-hw-info"
    };
    if (std::find(std::begin(allowed), std::end(allowed), name) == std::end(allowed))
        throw std::invalid_argument("unknown command: " + std::string(name));
#else
    (void)name;
#endif
}

bool CommandDispatcher::run_offline(std::string_view name, const std::vector<std::string> &args) {
#ifdef GM86X_UPGRADE_ONLY
    validate_command(name);
    (void)args;
    return false;
#else
    return detail::RegisterCommandGroup::try_run_offline(name, args);
#endif
}

void CommandDispatcher::print_help(const std::string &exeName) {
#ifdef GM86X_UPGRADE_ONLY
    std::cout << R"(
    -r, --retries <count>    poll retries, default 1000
)";
#ifdef _WIN32
    std::cout << R"(    -t, --interval <sec>     poll interval, default 0.005
)";
#else
    std::cout << R"(    -i, --interval <sec>     poll interval, default 0.005
)";
#endif
    std::cout << R"(
    --seq <hex>              request sequence, default 01
    --wait-state <0|1>       disable/enable I2C wait-state mode
    --buffer-updates <0|1>   override buffer mode for update commands
    --end-update             mark the following update chunk as the final chunk
    -h, --help               show this help

Commands:
    low-power-mode [0|1]
    update-sys-file <bin_file> [start_offset32] [chunk_size]
    update-cfg-file <bin_file> [start_offset32] [chunk_size]
    update-boot-file <password32> <bin_file> [start_offset32] [chunk_size]
    erase-calib
    format-userdata
    erase-userset <slot|all>
    mcu-reset
    read-sn
    get-hw-info
)";
    (void)exeName;
#else
    std::cout << R"(
    -r, --retries <count>    poll retries, default 1000
)";
#ifdef _WIN32
    std::cout << R"(    -t, --interval <sec>     poll interval, default 0.005
)";
#else
    std::cout << R"(    -i, --interval <sec>     poll interval, default 0.005
)";
#endif
    std::cout << R"(
    --seq <hex>              request sequence, default 01
    --wait-state <0|1>       disable/enable I2C wait-state mode
    --buffer-updates <0|1>   override buffer mode for update commands
    --end-update             mark the following update chunk as the final chunk
    -h, --help               show this help

Commands:
    probe
    raw-read <reg> <len>
    raw-write <reg> <byte...>
    send <opcode> [payload_byte...]
    ping [payload_byte...]
    ping-random <size>
    get-status
    mcu-reset
    set-reset <0|1>
    get-hw-info
    get-fw-version
    get-timestamp
    set-timestamp <timestamp_u64>
    time-sync-exchange
    adjust-timestamp <adjustment_i64_us>
    smooth-set-timestamp <timestamp_u64>
    set-pps-mode <0|1>
    de100-read <reg16>
    de100-write <reg16> <value8>
    de100-read-reg32-val8 <reg32>
    de100-write-reg32-val8 <reg32> <value8>
    de100-read-reg32-val32 <reg32>
    de100-write-reg32-val32 <reg32> <value32>
    de100-dump-reg32 <addr32> <count>
    de100-dump-registers [--module <regex>] [--start <addr32>] [--end <addr32>]
                         [--include-wo] [--list-only] [--fail-fast] [-o <csv_file>]
    de100-dump-match-debug-reg [probe_reg]
    de100-dump-aec [1|2|all]
    de100-record-aec [1|2|all] --output <csv_file> [--count <cycles>] [--interval-ms <ms>]
                     [--device <name>] [--firmware <version>] [--sensor <name>]
    de100-get-statistics [<sof_eof_num_base_addr> <err_num_base_addr>]
    de100-subsnr-read <1|2|left|right> <reg16>
    de100-subsnr-write <1|2|3|left|right|all> <reg16> <value16>
    isp-read <reg16>
    isp-write <reg16> <value8>
    isp-subsnr-read <reg16>
    isp-subsnr-write <reg16> <value16>
    isp-flash-status
    isp-flash-abort
    isp-flash-update <image.src>
    post-processor-raw-write <byte...>
    post-processor-raw-read <size>
    post-processor-hw-raw-write <byte...>
    post-processor-hw-raw-read <size>
    post-processor-register-write <reg> <byte...>
    post-processor-register-read <reg> <size>
    post-processor-get-statistics
    post-processor-cmd ping [payload_byte...]
    post-processor-cmd get-status
    post-processor-cmd get-caps
    post-processor-cmd stream-control <stream_id> <action> <format> <width> <height> <frame_interval> <flags>
    post-processor-cmd get-stream-state <stream_id>
    post-processor-cmd reset-pipeline <stream_id>
    post-processor-cmd set-test-pattern <stream_id> <enable>
    post-processor-cmd get-stream-caps
    post-processor-cmd get-statistics
    post-processor-cmd clear-statistics
    post-processor-cmd reset-usb
    post-processor-cmd ota-control <ota_payload_byte...>
    post-processor-cmd fpga-reg-read <register_address>
    post-processor-cmd fpga-reg-write <register_address> <value>
    post-processor-cmd fpga-reg-bulk-read <start_register_address> <num_registers>
    post-processor-cmd fpga-reg-bulk-write <start_register_address> <num_registers> <values...>
    imu-read <count>
    temp-read <0|1|2|3|left|right|laser|laser2> [include_range:0|1]
    set-auto-userset-slot <slot>
    get-auto-userset-slot
    apply-userset <slot>
    low-power-mode [0|1]
    isp-get-version
    gige-read <addr32|name> <size>
    gige-get-xml [out_file.zip|out_file.xml]
    gige-write <addr32|name> <size> <byte...>
    gige-batch <read addr size | write addr size byte...> ...
    gige-get-access-map [start_index count]
    gige-get-access-map-count
    gige-get-long-ack-time-map [start_index count]
    gige-get-long-ack-time-map-count
    gige-read-u32 <addr32|name>
    gige-read-i32 <addr32|name>
    gige-read-float <addr32|name>
    gige-write-u32 <addr32|name> <value>
    gige-write-i32 <addr32|name> <value>
    gige-write-float <addr32|name> <value>
    read-userset <slot> <offset32> <size>
    read-userset-slot <slot> <out_file>
    list-userset-addr <slot>
    read-userset-addr <slot> [addr32|name]
    read-calib <out_file>
    list-calib-addr
    read-calib-addr [addr32|name]
    read-sn
    write-sn <sn>
    erase-userset <slot|all>
    erase-calib
    format-userdata
    update-sys-chunk <offset32> <byte...>
    update-boot-chunk <password32> <offset32> <byte...>
    update-cfg-chunk <offset32> <byte...>
    update-calib-chunk <offset32> <byte...>
    update-userset-chunk <slot> <offset32> <byte...>
    update-userdata-chunk <offset32> <byte...>
    update-sys-file <bin_file> [start_offset32] [chunk_size]
    update-boot-file <password32> <bin_file> [start_offset32] [chunk_size]
    update-cfg-file <bin_file> [start_offset32] [chunk_size]
    update-calib-file <bin_file> [start_offset32] [chunk_size]
    update-userset-file <slot> <bin_file> [start_offset32] [chunk_size]
    update-userdata-file <bin_file> [start_offset32] [chunk_size]
    percipio-debug <op> [payload_byte...]
    percipio-debug-unlock <password32>
    percipio-debug-lock
    percipio-debug-read32 <addr32>
    percipio-debug-write32 <addr32> <value32>
    percipio-debug-status-log <0|1>
    percipio-debug-sleep-ms <ms>
    percipio-debug-run-bin <bin_file> [chunk_size]
                           [--args-file <file>] [--result-size <bytes>] [--out <file>]

Notes:
    - gige-get-xml reads GevFirstURL: .zip saves raw bytes, .xml saves extracted XML,
      and no filename prints the extracted XML. URL address and size are hexadecimal.
      XML extraction requires a build with compatible zlib; raw .zip download is always available.
      Read chunks use the transport response payload limit (I2C=8192, UVC=250 bytes).
    - Integer arguments without a prefix use decimal; use 0x, 0b, 0o, or 0d to select a base.
    - GigE and read-*-addr addresses also accept regaddr_convert register names.
      Use the full name printed by regaddr_convert, for example:
      DepthCategory_RegAddr+StreamExposureTime_RegAddr.
      Unknown or ambiguous names are rejected before sending a request.
    - read-calib-addr and read-userset-addr without an address read all entries.
    - This tool uses the Linux I2C_RDWR backend instead of debugfs node.
    - Per-request timing logs are enabled by default.
    - post-processor-get-statistics reads FPGA debug registers 0x00110060..0x0011009C.
      The register block is not an atomic snapshot; counters reset only with global system reset.
    - Non-zero device or post-processor command status is reported as an error and exits non-zero.
    - de100-dump-registers reads the embedded documented DE100 register list; use
      --list-only to show the filtered list without connecting to a device.
      Global options can be specified before or after the command.
    - Userset slots for write/update/erase commands are 0..128.
    - --buffer-updates 1 sets offset bit31; --buffer-updates 0 clears it.
    - Without --buffer-updates, file update commands use their default buffer mode.
    - --end-update sets offset bit30.
    - update-boot-chunk requires a little-endian password32 argument.
    - Default chunk sizes are sys/cfg/calib/userdata=8188, boot=8184, userset=8187.
    - percipio-debug-run-bin uses the buffer-based plugin ABI (old plugins must be rebuilt).
      Parameters are raw bytes; default result capacity is the transport limit minus 4.
      Non-zero plugin status exits non-zero; --out saves result bytes, excluding status.
    - Memory read/write and plugin percipio-debug operations require
      percipio-debug-unlock first. Unlock persists across tool invocations
      until MCU reset, percipio-debug-lock, or a failed unlock request.
      The password32 is sent in plaintext; it does not prevent interception or replay.

Examples:
    )" << exeName << R"( mcu-reset
    )" << exeName << R"( get-status
    )" << exeName << R"( get-hw-info
    )" << exeName << R"( read-sn
    )" << exeName << R"( imu-read 1
    )" << exeName << R"( set-timestamp 1778837956645321
    )" << exeName << R"( time-sync-exchange
    )" << exeName << R"( adjust-timestamp -250
    )" << exeName << R"( smooth-set-timestamp 1778837956645321
    )" << exeName << R"( temp-read left
    )" << exeName << R"( erase-userset all
    )" << exeName << R"( erase-calib
    )" << exeName << R"( format-userdata
    )" << exeName << R"( gige-get-access-map
    )" << exeName << R"( gige-get-xml TyGevCam.zip
    )" << exeName << R"( gige-get-xml PercipioStdGenICam.xml
    )" << exeName << R"( gige-get-xml
    )" << exeName << R"( read-userset-slot 0 userset_slot0.bin
    )" << exeName << R"( read-calib calib.bin
    )" << exeName << R"( update-boot-file 0xffffffff boot.bin
    )" << exeName << R"( update-sys-file sys.bin
    )" << exeName << R"( update-cfg-file cfg.bin
)";
#endif
}

} // namespace gm86x