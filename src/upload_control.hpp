#pragma once

#include <atomic>
#include <memory>

#include <libtorrent/fwd.hpp>

namespace bt {

struct UploadControl {
    std::atomic_bool enabled{true};
};

std::shared_ptr<UploadControl> install_upload_control(
    libtorrent::add_torrent_params& params, bool enabled);

} // namespace bt
