#include "bt_download/proxy_config.hpp"

#include <array>
#include <charconv>
#include <boost/asio/ip/address.hpp>
#include <limits>
#include <stdexcept>
#include <string_view>

namespace bt {
namespace {

constexpr std::size_t max_proxy_url_bytes = 4096;
constexpr std::size_t max_proxy_host_bytes = 255;
constexpr std::size_t max_proxy_credential_bytes = 1024;
constexpr std::size_t max_bypass_rules = 256;
constexpr std::size_t max_bypass_rule_bytes = 512;

std::string lowercase_ascii(std::string value) {
    for (auto& character : value) {
        if (character >= 'A' && character <= 'Z') character += 'a' - 'A';
    }
    return value;
}

bool wildcard_match(std::string_view pattern, std::string_view value) {
    std::size_t pattern_index = 0;
    std::size_t value_index = 0;
    std::size_t wildcard_index = std::string_view::npos;
    std::size_t wildcard_value_index = 0;
    while (value_index < value.size()) {
        if (pattern_index < pattern.size() && pattern[pattern_index] == value[value_index]) {
            ++pattern_index;
            ++value_index;
        } else if (pattern_index < pattern.size() && pattern[pattern_index] == '*') {
            wildcard_index = pattern_index++;
            wildcard_value_index = value_index;
        } else if (wildcard_index != std::string_view::npos) {
            pattern_index = wildcard_index + 1;
            value_index = ++wildcard_value_index;
        } else {
            return false;
        }
    }
    while (pattern_index < pattern.size() && pattern[pattern_index] == '*') ++pattern_index;
    return pattern_index == pattern.size();
}

template<std::size_t Size>
bool prefix_matches(const std::array<unsigned char, Size>& address,
                    const std::array<unsigned char, Size>& subnet, unsigned int prefix) {
    if (prefix > Size * 8) return false;
    for (std::size_t index = 0; index < Size && prefix > 0; ++index) {
        const auto count = prefix >= 8 ? 8 : prefix;
        const auto mask = (0xffU << (8 - count)) & 0xffU;
        if ((address[index] & mask) != (subnet[index] & mask)) return false;
        prefix -= count;
    }
    return true;
}

bool subnet_matches(std::string_view host, const std::string& rule) {
    const auto slash = rule.find('/');
    auto network = rule.substr(0, slash);
    const auto prefix_text = std::string_view(rule).substr(slash + 1);
    unsigned int prefix = 0;
    const auto [end, result] = std::from_chars(
        prefix_text.data(), prefix_text.data() + prefix_text.size(), prefix);
    if (result != std::errc{} || end != prefix_text.data() + prefix_text.size()) return false;
    if (network.find(':') == std::string::npos) {
        std::size_t dots = 0;
        for (const auto character : network) if (character == '.') ++dots;
        for (; dots < 3; ++dots) network += ".0";
    }
    boost::system::error_code error;
    const auto address = boost::asio::ip::make_address(host, error);
    if (error) return false;
    const auto subnet = boost::asio::ip::make_address(network, error);
    if (error || address.is_v4() != subnet.is_v4()) return false;
    return address.is_v4()
        ? prefix_matches(address.to_v4().to_bytes(), subnet.to_v4().to_bytes(), prefix)
        : prefix_matches(address.to_v6().to_bytes(), subnet.to_v6().to_bytes(), prefix);
}

std::optional<std::string> optional_string(
    const nlohmann::json& value, std::string_view name, std::size_t max_bytes) {
    if (!value.contains(name)) return std::nullopt;
    const auto& field = value.at(name);
    if (field.is_null()) return std::nullopt;
    if (!field.is_string()) {
        throw std::invalid_argument(std::string(name) + " must be a string or null");
    }
    auto result = field.get<std::string>();
    if (result.empty() || result.size() > max_bytes) {
        throw std::invalid_argument(std::string(name) + " has an invalid length");
    }
    return result;
}

std::string required_string(
    const nlohmann::json& value, std::string_view name, std::size_t max_bytes) {
    const auto result = optional_string(value, name, max_bytes);
    if (!result) throw std::invalid_argument(std::string(name) + " is required");
    return *result;
}

} // namespace

bool proxy_bypassed(std::string host, const std::vector<std::string>& rules) {
    host = lowercase_ascii(std::move(host));
    while (!host.empty() && host.back() == '.') host.pop_back();
    if (host.size() > 1 && host.front() == '[' && host.back() == ']') {
        host = host.substr(1, host.size() - 2);
    }
    for (auto rule : rules) {
        rule = lowercase_ascii(std::move(rule));
        if (rule == "<local>" && host.find_first_of(".:") == std::string::npos) return true;
        if (rule.find('/') != std::string::npos) {
            if (subnet_matches(host, rule)) return true;
        } else if (wildcard_match(rule, host)) {
            return true;
        }
    }
    return false;
}

EngineProxyConfig parse_proxy_config(const nlohmann::json& value) {
    if (!value.is_object()) throw std::invalid_argument("proxy must be an object");
    if (!value.contains("enabled") || !value.at("enabled").is_boolean()) {
        throw std::invalid_argument("proxy.enabled must be a boolean");
    }

    EngineProxyConfig result;
    result.enabled = value.at("enabled").get<bool>();
    result.http_proxy = optional_string(value, "httpProxy", max_proxy_url_bytes);
    result.https_proxy = optional_string(value, "httpsProxy", max_proxy_url_bytes);

    if (value.contains("bypass")) {
        const auto& bypass = value.at("bypass");
        if (!bypass.is_array() || bypass.size() > max_bypass_rules) {
            throw std::invalid_argument("proxy.bypass must be an array with at most 256 entries");
        }
        result.bypass.reserve(bypass.size());
        for (const auto& rule : bypass) {
            if (!rule.is_string()) throw std::invalid_argument("proxy.bypass entries must be strings");
            auto text = rule.get<std::string>();
            if (text.empty() || text.size() > max_bypass_rule_bytes) {
                throw std::invalid_argument("proxy.bypass entry has an invalid length");
            }
            result.bypass.push_back(std::move(text));
        }
    }

    if (value.contains("peerProxy") && !value.at("peerProxy").is_null()) {
        const auto& peer = value.at("peerProxy");
        if (!peer.is_object()) throw std::invalid_argument("proxy.peerProxy must be an object or null");
        if (!peer.contains("port") || !peer.at("port").is_number_integer()) {
            throw std::invalid_argument("proxy.peerProxy.port must be an integer");
        }
        const auto port = peer.at("port").get<std::int64_t>();
        if (port < 1 || port > (std::numeric_limits<std::uint16_t>::max)()) {
            throw std::invalid_argument("proxy.peerProxy.port must be between 1 and 65535");
        }
        PeerProxyEndpoint endpoint;
        endpoint.host = required_string(peer, "host", max_proxy_host_bytes);
        endpoint.port = static_cast<std::uint16_t>(port);
        endpoint.username = optional_string(peer, "username", max_proxy_credential_bytes).value_or("");
        endpoint.password = optional_string(peer, "password", max_proxy_credential_bytes).value_or("");
        result.peer_proxy = std::move(endpoint);
    }
    return result;
}

nlohmann::json proxy_status_json(const EngineProxyConfig& config) {
    return {
        {"enabled", config.enabled},
        {"httpConfigured", config.enabled && config.http_proxy.has_value()},
        {"httpsConfigured", config.enabled && config.https_proxy.has_value()},
        {"peerConfigured", config.enabled && config.peer_proxy.has_value()},
    };
}

} // namespace bt
