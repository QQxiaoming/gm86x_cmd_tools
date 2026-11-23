#include "cli.hpp"
#include "protocol.hpp"

#include <cassert>
#include <chrono>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

struct Operation {
    bool write;
    std::uint8_t reg;
    std::vector<std::uint8_t> data;
};

class ScriptedTransport : public gm86x::I2cTransport {
  public:
    std::vector<Operation> script;
    std::size_t next = 0;

    void write(std::uint8_t reg, const std::vector<std::uint8_t> &data) override {
        assert(next < script.size());
        const auto &op = script[next++];
        assert(op.write && op.reg == reg && op.data == data);
    }

    std::vector<std::uint8_t> read(std::uint8_t reg, std::size_t length) override {
        assert(next < script.size());
        const auto &op = script[next++];
        assert(!op.write && op.reg == reg && op.data.size() == length);
        return op.data;
    }
};

void expect_error(gm86x::ProtocolClient &client, bool enabled) {
    bool failed = false;
    try {
        client.set_wait_state(enabled);
    } catch (const std::runtime_error &) {
        failed = true;
    }
    assert(failed);
}

} // namespace

int main() {
    using namespace std::chrono_literals;
    {
        ScriptedTransport transport{ };
        transport.script = {
            {true, 0x10, {1, 2, 0, 0}},
            {false, 0x66, {0}},
            {false, 0x66, {0x5a}},
            {false, 0x60, {1, 2, 0, 1, 0}},
            {false, 0x65, {0xab}},
            {true, 0x66, {0}},
        };
        gm86x::ProtocolClient client(transport);
        client.set_polling(2, 0us);
        const auto response = client.command(1, 2);
        assert(response.payload == std::vector<std::uint8_t>{0xab});
        assert(transport.next == transport.script.size());
    }
    {
        ScriptedTransport transport;
        transport.script = {
            {false, 0x02, {0x10}},
            {true, 0x07, {1}},
            {false, 0x07, {1}},
            {true, 0x10, {1, 2, 0, 0}},
            {false, 0x60, {1, 2, 0, 1, 0}},
            {false, 0x65, {0xab}},
            {true, 0x66, {0}},
            {false, 0x02, {0x10}},
            {true, 0x07, {0}},
            {false, 0x07, {0}},
            {true, 0x10, {2, 3, 0, 0}},
            {false, 0x66, {0x5a}},
            {false, 0x60, {2, 3, 0, 0, 0}},
            {true, 0x66, {0}},
        };
        gm86x::ProtocolClient client(transport);
        client.set_wait_state(true);
        assert(client.command(1, 2).payload == std::vector<std::uint8_t>{0xab});
        client.set_wait_state(false);
        assert(client.command(2, 3).payload.empty());
        assert(transport.next == transport.script.size());
    }
    {
        ScriptedTransport transport;
        transport.script = {{false, 0x02, {0}}};
        gm86x::ProtocolClient client(transport);
        expect_error(client, true);
        assert(transport.next == transport.script.size());
    }
    {
        ScriptedTransport transport;
        transport.script = {{false, 0x02, {0x10}}, {true, 0x07, {1}}, {false, 0x07, {0}}};
        gm86x::ProtocolClient client(transport);
        expect_error(client, true);
        assert(transport.next == transport.script.size());
    }
    for (const auto transport : {gm86x::CliTransport::I2c, gm86x::CliTransport::LinuxUvc,
                                 gm86x::CliTransport::WindowsUvc}) {
        const auto normalized = gm86x::normalize_global_options(
            {"tool", "get-hw-info", "--wait-state", "1"}, transport);
        assert((normalized == std::vector<std::string>{"tool", "--wait-state", "1", "get-hw-info"}));
    }
}
