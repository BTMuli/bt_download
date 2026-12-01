#include "bt_download/posix_process_input.hpp"

#include <cerrno>
#include <csignal>
#include <poll.h>
#include <stdexcept>
#include <unistd.h>

namespace bt {
namespace {
volatile std::sig_atomic_t stopping = 0;
void request_stop(int) { stopping = 1; }
}

PosixProcessInput::PosixProcessInput(std::size_t max_line_bytes)
    : parent_(getppid()), max_line_bytes_(max_line_bytes) {
    struct sigaction stop_action {};
    stop_action.sa_handler = request_stop;
    sigemptyset(&stop_action.sa_mask);
    struct sigaction pipe_action {};
    pipe_action.sa_handler = SIG_IGN;
    sigemptyset(&pipe_action.sa_mask);
    if (sigaction(SIGTERM, &stop_action, nullptr) != 0
        || sigaction(SIGINT, &stop_action, nullptr) != 0
        || sigaction(SIGPIPE, &pipe_action, nullptr) != 0) {
        throw std::runtime_error("cannot install download engine signal handlers");
    }
}

bool PosixProcessInput::read_line(std::string& line) {
    line.clear();
    for (;;) {
        // EOF normally detects parent death. Also check the parent identity
        // when another process has inherited a copy of the pipe's write end.
        if (stopping || parent_ <= 1 || getppid() != parent_) return false;
        while (position_ < buffer_.size()) {
            const char value = buffer_[position_++];
            if (value == '\n') return true;
            // Retain one extra byte so ProtocolServer reports FRAME_TOO_LARGE,
            // but keep memory bounded while consuming the rest of that frame.
            if (line.size() <= max_line_bytes_) line.push_back(value);
        }
        if (eof_) return !line.empty();
        struct pollfd input {STDIN_FILENO, POLLIN, 0};
        const int ready = poll(&input, 1, 250);
        if (ready < 0 && errno == EINTR) continue;
        if (ready < 0 || (input.revents & (POLLERR | POLLNVAL))) return false;
        if (ready == 0) continue;
        char bytes[4096];
        const auto count = read(STDIN_FILENO, bytes, sizeof(bytes));
        if (count < 0 && errno == EINTR) continue;
        if (count < 0) return false;
        eof_ = count == 0;
        buffer_.assign(bytes, static_cast<std::size_t>(count));
        position_ = 0;
    }
}

} // namespace bt
