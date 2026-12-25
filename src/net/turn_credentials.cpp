#include "turn_credentials.hpp"
#include <algorithm>
#include <chrono>
#include <wiistero/client.hpp>
#include <wiistero/http.hpp>
#include <wiistero/json.hpp>
#include <wiistero/spi/platform.h>

namespace Net {
namespace {

using Clock = std::chrono::steady_clock;

constexpr uint32_t TIMEOUT_MS = 3000;

void collectUrls(const wiistero::Json& v, std::vector<std::string>& out) {
    if (v.isString()) {
        out.push_back(v.asString());
    } else if (v.isArray()) {
        for (const auto& it : v.items()) {
            if (it.isString()) out.push_back(it.asString());
        }
    }
}

struct Cache {
    std::vector<wiistero::IceServer> servers;
    Clock::time_point validUntil{};
    Clock::time_point retryAfter{};
};
Cache g_cache;

// A Client's ICE servers are fixed when it is constructed, so the request goes through a short-lived client that is shut down
// before the game's real one is created.
bool httpGetJson(const wiistero::WiisteroConfig& cfg, const std::string& url, wiistero::Json& json, std::string& error) {
    wiistero::Client probe(cfg);
    if (!probe.initialize()) {
        error = probe.lastError().empty() ? "network init failed" : probe.lastError();
        return false;
    }
    bool done = false;
    wiistero::HttpResponse response;
    wiistero::HttpRequest req;
    req.url = url;
    req.timeoutMs = TIMEOUT_MS;
    req.maxBodyBytes = 64 * 1024;
    wiistero::httpRequest(probe, std::move(req), [&](const wiistero::HttpResponse& r) {
        response = r;
        done = true;
    });
    const auto deadline = Clock::now() + std::chrono::milliseconds(TIMEOUT_MS + 1000);
    const wsp_platform* plat = wsp_platform_default();
    while (!done && Clock::now() < deadline) {
        probe.update();
        if (!done && plat && plat->sleep_ms) plat->sleep_ms(5);
    }
    probe.shutdown();
    if (!done) {
        error = "timed out";
        return false;
    }
    if (!response.ok || response.status != 200) {
        error = response.ok ? "HTTP status " + std::to_string(response.status) : response.error;
        return false;
    }
    if (!wiistero::Json::parse(response.body, json) || !json.isObject()) {
        error = "response is not JSON";
        return false;
    }
    return true;
}

} // namespace

bool turnIceServers(const wiistero::WiisteroConfig& cfg, const std::string& url, std::vector<wiistero::IceServer>& out,
                    std::string& error) {
    const auto now = Clock::now();
    if (!g_cache.servers.empty() && now < g_cache.validUntil) {
        out.insert(out.end(), g_cache.servers.begin(), g_cache.servers.end());
        return true;
    }
    if (now < g_cache.retryAfter) {
        error = "retrying later";
        return false;
    }
    g_cache.retryAfter = now + std::chrono::seconds(30);

    wiistero::Json json;
    if (!httpGetJson(cfg, url, json, error)) return false;
    std::vector<wiistero::IceServer> list;
    for (const auto& item : json.get("iceServers").items()) {
        wiistero::IceServer s;
        collectUrls(item.get("urls"), s.urls);
        if (s.urls.empty()) continue;
        s.username = item.get("username").asString("");
        s.credential = item.get("credential").asString("");
        list.push_back(std::move(s));
    }
    if (list.empty()) {
        error = "response has no iceServers";
        return false;
    }
    const int64_t ttl = json.get("ttl").asInt(14400);
    g_cache.servers = list;
    g_cache.validUntil = now + std::chrono::seconds(std::max<int64_t>(60, ttl - 60));
    out.insert(out.end(), list.begin(), list.end());
    return true;
}

} // namespace Net
