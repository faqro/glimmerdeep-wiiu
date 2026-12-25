#pragma once
#include <string>
#include <vector>
#include <wiistero/config.hpp>

namespace Net {

// Fetches short-lived TURN credentials from the glimmerdeep turn-credentials Worker (the same endpoint the Phaser version reads from
// VITE_TURN_CREDENTIALS_URL) with Wiistero's HTTP API, using the TLS settings of `cfg`, and appends them to `out`. Blocks for at most
// a few seconds. Results are cached until shortly before their TTL ends and a failure is not retried for 30 s. Returns false if no
// servers could be obtained.
bool turnIceServers(const wiistero::WiisteroConfig& cfg, const std::string& url, std::vector<wiistero::IceServer>& out,
                    std::string& error);

} // namespace Net
