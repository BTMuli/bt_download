#pragma once

#include <cstddef>
#include <string>
#include <sys/types.h>

namespace bt {

// Main-process input only. Signal handlers merely set a flag; shutdown and
// checkpoint writes always run on the normal protocol thread.
class PosixProcessInput {
public:
    explicit PosixProcessInput(std::size_t max_line_bytes);
    bool read_line(std::string& line);

private:
    pid_t parent_;
    std::size_t max_line_bytes_;
    std::string buffer_;
    std::size_t position_{0};
    bool eof_{false};
};

} // namespace bt
