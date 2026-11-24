#include "upload_control.hpp"

#include <utility>

#include <libtorrent/add_torrent_params.hpp>
#include <libtorrent/bt_peer_connection.hpp>
#include <libtorrent/extensions.hpp>
#include <libtorrent/peer_connection_handle.hpp>

namespace bt {
namespace lt = libtorrent;
namespace {

class UploadPeerPlugin final : public lt::peer_plugin {
public:
    UploadPeerPlugin(std::shared_ptr<UploadControl> control,
        lt::peer_connection_handle connection)
        : control_(std::move(control)), connection_(std::move(connection)),
          was_enabled_(control_->enabled.load()) {}

    bool on_request(const lt::peer_request& request) override {
        if (control_->enabled.load()) return false;
        connection_.choke_this_peer();
        // Also reject allowed-fast requests, which may arrive while choked.
        if (const auto peer = lt::bt_peer_connection_handle(connection_).native_handle()) {
            peer->write_reject_request(request);
        }
        return true;
    }

    void tick() override {
        const bool enabled = control_->enabled.load();
        if (!enabled) connection_.choke_this_peer();
        else if (!was_enabled_) connection_.maybe_unchoke_this_peer();
        was_enabled_ = enabled;
    }

private:
    std::shared_ptr<UploadControl> control_;
    lt::peer_connection_handle connection_;
    bool was_enabled_;
};

class UploadTorrentPlugin final : public lt::torrent_plugin {
public:
    explicit UploadTorrentPlugin(std::shared_ptr<UploadControl> control)
        : control_(std::move(control)) {}

    std::shared_ptr<lt::peer_plugin> new_connection(
        const lt::peer_connection_handle& connection) override {
        if (connection.type() != lt::connection_type::bittorrent) return {};
        return std::make_shared<UploadPeerPlugin>(control_, connection);
    }

private:
    std::shared_ptr<UploadControl> control_;
};

} // namespace

std::shared_ptr<UploadControl> install_upload_control(
    lt::add_torrent_params& params, bool enabled) {
    auto control = std::make_shared<UploadControl>();
    control->enabled.store(enabled);
    params.extensions.push_back([control](const lt::torrent_handle&, lt::client_data_t) {
        return std::make_shared<UploadTorrentPlugin>(control);
    });
    return control;
}

} // namespace bt
