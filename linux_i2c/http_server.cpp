#include "http_server.hpp"
#include "http_script.hpp"

#include <arpa/inet.h>
#include <cerrno>
#include <csignal>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

namespace gm86x {
namespace {

bool read_exact(int fd, void *buffer, std::size_t length) {
    auto *p = static_cast<char *>(buffer);
    std::size_t done = 0;
    while (done < length) {
        const auto n = ::read(fd, p + done, length - done);
        if (n == 0) {
            if (done == 0) return false;
            throw std::runtime_error("truncated HTTP worker request");
        }
        if (n < 0) {
            if (errno == EINTR) continue;
            throw std::runtime_error(std::string("HTTP worker read: ") + std::strerror(errno));
        }
        done += static_cast<std::size_t>(n);
    }
    return true;
}

void write_exact(int fd, const void *buffer, std::size_t length) {
    const auto *p = static_cast<const char *>(buffer);
    std::size_t done = 0;
    while (done < length) {
        const auto n = ::send(fd, p + done, length - done, MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR) continue;
            throw std::runtime_error(std::string("HTTP worker write: ") + std::strerror(errno));
        }
        if (n == 0) throw std::runtime_error("HTTP worker write returned zero");
        done += static_cast<std::size_t>(n);
    }
}

std::uint32_t read_u32(int fd) {
    std::uint32_t value;
    if (!read_exact(fd, &value, sizeof(value))) throw std::runtime_error("truncated HTTP worker request");
    return ntohl(value);
}

std::string read_string(int fd) {
    const auto length = read_u32(fd);
    if (length > 65536U) throw std::runtime_error("HTTP worker argument too long");
    std::string value(length, '\0');
    if (length && !read_exact(fd, value.data(), length)) throw std::runtime_error("truncated HTTP worker argument");
    if (value.find('\0') != std::string::npos) throw std::runtime_error("NUL in HTTP worker argument");
    return value;
}

void send_result(int fd, std::uint32_t status, const std::string &message) {
    const std::uint32_t header[] = {htonl(status), htonl(static_cast<std::uint32_t>(message.size()))};
    write_exact(fd, header, sizeof(header));
    write_exact(fd, message.data(), message.size());
}

class RedirectStreams {
public:
    RedirectStreams(std::ostream &out, std::ostream &err) : old_out_(std::cout.rdbuf(out.rdbuf())),
                                                             old_err_(std::cerr.rdbuf(err.rdbuf())) {}
    ~RedirectStreams() {
        std::cout.flush();
        std::cerr.flush();
        std::cout.rdbuf(old_out_);
        std::cerr.rdbuf(old_err_);
    }
private:
    std::streambuf *old_out_;
    std::streambuf *old_err_;
};

int worker(int fd, CommandContext &context) {
    CommandDispatcher dispatcher(context);
    const auto original_directory = std::filesystem::current_path();
    for (;;) {
        std::uint32_t raw_count;
        if (!read_exact(fd, &raw_count, sizeof(raw_count))) return 0;
        const auto count = ntohl(raw_count);
        if (count < 2 || count > 130) throw std::runtime_error("invalid HTTP worker argument count");
        const auto directory = read_string(fd);
        const auto command = read_string(fd);
        std::vector<std::string> args;
        for (std::uint32_t i = 2; i < count; ++i) args.push_back(read_string(fd));
        std::uint32_t status = 1;
        std::string message;
        try {
            std::filesystem::current_path(directory);
            if (command == "de100-record-aec") {
                const std::filesystem::path control_path = directory + ".control";
                const std::filesystem::path ack_path = directory + ".ack";
                context.aec_control = [control_path, ack_path, last = std::string{}]() mutable {
                    std::ifstream input(control_path);
                    std::string requested;
                    if (!(input >> requested)) throw std::runtime_error("cannot read AEC control");
                    if (requested != "run" && requested != "pause" && requested != "stop")
                        throw std::runtime_error("invalid AEC control");
                    if (requested != last) {
                        const auto temporary = ack_path.string() + ".tmp";
                        std::ofstream output(temporary, std::ios::trunc);
                        output << requested << '\n';
                        output.close();
                        if (!output) throw std::runtime_error("cannot write AEC control acknowledgement");
                        std::filesystem::rename(temporary, ack_path);
                        last = requested;
                    }
                    return requested == "stop" ? AecControl::stop :
                           requested == "pause" ? AecControl::pause : AecControl::run;
                };
            }
            std::ofstream out("__stdout", std::ios::binary | std::ios::trunc);
            std::ofstream err("__stderr", std::ios::binary | std::ios::trunc);
            if (!out || !err) throw std::runtime_error("cannot open job output files");
            bool output_failed;
            {
                RedirectStreams redirect(out, err);
                try {
                    status = dispatcher.run(command, args) == 0 ? 0U : 1U;
                    if (status != 0) message = "command returned nonzero";
                } catch (const AecStopped &error) {
                    status = 2;
                    message = error.what();
                    std::cerr << "AEC recording stopped; partial CSV retained\n";
                } catch (const std::exception &error) {
                    message = error.what();
                    std::cerr << "ERROR: " << message << '\n';
                }
                std::cout.flush();
                std::cerr.flush();
                output_failed = !std::cout || !std::cerr;
            }
            std::cout.clear();
            std::cerr.clear();
            out.close();
            err.close();
            if (output_failed || !out || !err) {
                status = 1;
                message = "cannot write job output";
            }
        } catch (const std::exception &error) {
            message = error.what();
        }
        context.aec_control = {};
        std::filesystem::current_path(original_directory);
        send_result(fd, status, message);
    }
}
}

int run_http_server(CommandContext &context, const std::string &bind_address, std::uint16_t port) {
    int listener = ::socket(AF_INET, SOCK_STREAM, 0);
    if (listener < 0) throw std::runtime_error(std::string("socket: ") + std::strerror(errno));
    int one = 1;
    if (::setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one)) < 0) {
        const auto error = std::string("setsockopt: ") + std::strerror(errno);
        ::close(listener);
        throw std::runtime_error(error);
    }
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(port);
    if (::inet_pton(AF_INET, bind_address.c_str(), &address.sin_addr) != 1) {
        ::close(listener);
        throw std::invalid_argument("--server requires a valid IPv4 address");
    }
    if (::bind(listener, reinterpret_cast<sockaddr *>(&address), sizeof(address)) < 0 ||
        ::listen(listener, 16) < 0) {
        const auto error = std::string("HTTP bind/listen: ") + std::strerror(errno);
        ::close(listener);
        throw std::runtime_error(error);
    }
    int sockets[2];
    if (::socketpair(AF_UNIX, SOCK_STREAM, 0, sockets) < 0) {
        const auto error = std::string("socketpair: ") + std::strerror(errno);
        ::close(listener);
        throw std::runtime_error(error);
    }
    std::cout.flush();
    std::cerr.flush();
    const auto pid = ::fork();
    if (pid < 0) {
        const auto error = std::string("fork: ") + std::strerror(errno);
        ::close(listener); ::close(sockets[0]); ::close(sockets[1]);
        throw std::runtime_error(error);
    }
    if (pid == 0) {
        ::close(sockets[0]);
        if (::prctl(PR_SET_PDEATHSIG, SIGTERM) < 0 || ::getppid() == 1) _exit(1);
        const auto listener_arg = std::to_string(listener);
        const auto worker_arg = std::to_string(sockets[1]);
        ::execlp("python3", "python3", "-u", "-c", gm86x_http_script,
                 listener_arg.c_str(), worker_arg.c_str(), static_cast<char *>(nullptr));
        std::cerr << "cannot start python3 HTTP service: " << std::strerror(errno) << '\n';
        _exit(127);
    }
    ::close(listener);
    ::close(sockets[1]);
    int result = 0;
    try {
        result = worker(sockets[0], context);
    } catch (const std::exception &error) {
        std::cerr << "HTTP worker error: " << error.what() << '\n';
        result = 1;
        if (::kill(pid, SIGTERM) < 0 && errno != ESRCH)
            std::cerr << "cannot stop HTTP service: " << std::strerror(errno) << '\n';
    }
    ::close(sockets[0]);
    int status = 0;
    while (::waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) throw std::runtime_error(std::string("waitpid: ") + std::strerror(errno));
    }
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) result = 1;
    return result;
}
}
