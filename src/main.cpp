#include "bt_download/engine.hpp"
#include "bt_download/protocol.hpp"

#include <iostream>
#ifdef __APPLE__
#include "bt_download/posix_process_input.hpp"
#include <cstdlib>
#endif

int main() {
#ifdef __APPLE__
    bt::PosixProcessInput input(bt::max_frame_bytes);
    // Static OpenSSL must not retain the build machine's vcpkg CA path.
    // Honor an explicit override; otherwise use macOS's shipped PEM roots.
    if (std::getenv("SSL_CERT_FILE") == nullptr) {
        setenv("SSL_CERT_FILE", "/etc/ssl/cert.pem", 1);
    }
#endif
    bt::ProtocolServer* protocol = nullptr;
    bt::Engine engine([&protocol](const std::string& method, const nlohmann::json& params) {
        if (protocol != nullptr) protocol->send_event(method, params);
    });
    bt::ProtocolServer server(std::cin, std::cout, std::cerr,
        [&engine](const std::string& method, const nlohmann::json& params) { return engine.dispatch(method, params); });
    protocol = &server;
    server.send_event("event.ready", {
        {"protocolVersion", BT_DOWNLOAD_PROTOCOL_VERSION}, {"engineVersion", BT_DOWNLOAD_VERSION},
        {"features", nlohmann::json::array({"additionalTrackers", "limitedSeeding", "filePriorities",
            "taskDetails", "tabbedDetails", "httpDownloads", "httpMultiConnection",
            "systemProxy", "peerIdentity", "networkDiagnostics", "taskTrackers", "trackerPeerLinks",
            "taskUploadControl"})}});
#ifdef __APPLE__
    const int result = server.run([&input](std::string& line) { return input.read_line(line); });
#else
    const int result = server.run();
#endif
    if (!engine.shutdown_requested()) engine.dispatch("engine.shutdown", nlohmann::json::object());
    return result;
}
