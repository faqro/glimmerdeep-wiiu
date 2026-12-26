#include "net/net.hpp"
#include "assets_meta.hpp"
#include "core/save.hpp"
#include "data/palettes.hpp"
#include "net/turn_credentials.hpp"
#if __has_include("net/turn_config.hpp")
#include "net/turn_config.hpp"
#endif
#include <algorithm>
#include <cctype>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <coreinit/time.h>

namespace Net {

Session g_net;

namespace {

constexpr const char* APP_ID = "glimmerdeep-roguelike-v4";
constexpr int64_t HEARTBEAT_INTERVAL_MS = 3000;
constexpr int64_t PEER_STALE_TIMEOUT_MS = 12000;
constexpr const char* IDENTITY_PATH = "fs:/vol/external01/glimmerdeep/identity.key"; // WUT mounts the SD card at fs:/vol/external01
constexpr const char* NET_CFG_PATH = "fs:/vol/external01/glimmerdeep/net.cfg";
constexpr const char* NET_LOG_PATH = "fs:/vol/external01/glimmerdeep/net.log";
constexpr const char* CA_PATH = "fs:/vol/external01/glimmerdeep/cacert.pem";

const char* const DEFAULT_NOSTR[] = {
    "wss://nos.lol",
    "wss://relay.primal.net",
    "wss://relay.ditto.pub",
    "wss://bucket.coracle.social",
    "wss://nostr-01.yakihonne.com",
    "wss://nostr.overmind.lol",
};

const char* const DEFAULT_MQTT[] = {
    "wss://broker.emqx.io:8084/mqtt",
    "wss://public:public@public.cloud.shiftr.io",
    "wss://test.mosquitto.org:8081/mqtt",
    "wss://broker.hivemq.com:8884/mqtt",
};

void logNet(const char* fmt, ...) {
    if (!g_save.sdAvailable()) return;
    static FILE* f = std::fopen(NET_LOG_PATH, "wb");
    if (!f) return;
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    std::fprintf(f, "%s\n", buf);
    std::fflush(f);
}

std::string readFileStr(const char* path) {
    std::string out;
    if (FILE* f = std::fopen(path, "rb")) {
        char buf[4096];
        size_t n = 0;
        while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) out.append(buf, n);
        std::fclose(f);
    }
    return out;
}

std::vector<std::string> splitWords(const std::string& s) {
    std::vector<std::string> out;
    size_t i = 0;
    while (i < s.size()) {
        while (i < s.size() && (s[i] == ' ' || s[i] == ',')) ++i;
        size_t j = i;
        while (j < s.size() && s[j] != ' ' && s[j] != ',') ++j;
        if (j > i) out.push_back(s.substr(i, j - i));
        i = j;
    }
    return out;
}

} // namespace

const char* Session::channelName(int ch) {
    static const char* const names[CH_COUNT] = {
        "lobby", "start", "pstate", "wsync", "rsync",
        "attack", "interact", "playagain", "chat", "peer_left"
    };
    return names[ch];
}

int64_t Session::nowMs() const {
    return static_cast<int64_t>(OSTicksToMilliseconds(OSGetSystemTime()));
}

int64_t Session::epochMs() const {
    return wiistero::unixTime() * 1000;
}

void Session::loadNetOverrides() {
    if (!g_save.sdAvailable()) return;
    std::string text = readFileStr(NET_CFG_PATH);
    size_t pos = 0;
    while (pos < text.size()) {
        size_t eol = text.find('\n', pos);
        if (eol == std::string::npos) eol = text.size();
        std::string line = text.substr(pos, eol - pos);
        pos = eol + 1;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string k = line.substr(0, eq);
        std::string v = line.substr(eq + 1);
        if (k == "nostr_relays") overrideNostrRelays_ = v;
        else if (k == "mqtt_brokers") overrideMqttBrokers_ = v;
        else if (k == "verify_tls") verifyTls_ = (v != "0");
        else if (k == "verbose_log") verboseLog_ = (v == "1");
    }
}

std::vector<std::string> Session::relayUrls(Backend b) const {
    std::vector<std::string> urls = splitWords(b == Backend::Mqtt ? overrideMqttBrokers_ : overrideNostrRelays_);
    if (!urls.empty()) return urls;
    if (b == Backend::Mqtt) return std::vector<std::string>(std::begin(DEFAULT_MQTT), std::end(DEFAULT_MQTT));
    return std::vector<std::string>(std::begin(DEFAULT_NOSTR), std::end(DEFAULT_NOSTR));
}

std::string Session::newInviteCode() {
    static const char chars[] = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";
    std::string code;
    for (int i = 0; i < 4; ++i) code += chars[std::rand() % 32];
    return code;
}

bool Session::validInviteCode(const std::string& code) {
    if (code.size() != 4) return false;
    for (char c : code) {
        if (!std::strchr("ABCDEFGHJKLMNPQRSTUVWXYZ23456789", c)) return false;
    }
    return true;
}

wiistero::WiisteroConfig Session::makeConfig(Backend b) const {
    wiistero::WiisteroConfig cfg;
    cfg.appId = APP_ID;
    cfg.strategy = (b == Backend::Mqtt) ? wiistero::SignalingStrategy::MQTT : wiistero::SignalingStrategy::Nostr;
    cfg.trickleIce = false;
    cfg.relay.urls = relayUrls(b);
    cfg.tls.verifyPeer = verifyTls_;
    if (g_save.sdAvailable()) {
        std::string sdCa = readFileStr(CA_PATH);
        if (!sdCa.empty()) cfg.tls.caBundlePem = sdCa;
        cfg.identityPath = IDENTITY_PATH;
    }
    if (cfg.tls.caBundlePem.empty()) {
        cfg.tls.caBundlePem.assign(reinterpret_cast<const char*>(g_cacert_pem), g_cacert_pem_size > 0 ? g_cacert_pem_size - 1 : 0);
    }
    cfg.limits.maxPeers = MAX_PLAYERS - 1;
    cfg.limits.maxQueuedMessages = 512;
    cfg.limits.maxMessageBytes = 512 * 1024;
    cfg.limits.maxReceiveBytes = 1024 * 1024;
    cfg.limits.maxBufferedBytesPerPeer = 128 * 1024;
    return cfg;
}

bool Session::ensureStarted() {
    if (started_) return true;
    if (startFailed_) return false;
    loadNetOverrides();
    // Wiistero's own log (relay connects and failures, clock correction, ICE/DTLS progress) goes to the SD card's glimmerdeep/net.log next to
    // the game's lines; verbose_log=1 in net.cfg adds the debug level.
    wiistero::setLogLevel(verboseLog_ ? wiistero::LogLevel::Debug : wiistero::LogLevel::Info);
    wiistero::setLogHandler([](wiistero::LogLevel lv, const std::string& msg) {
        static const char* const tags[] = { "D", "I", "W", "E", "-" };
        logNet("[w%s] %s", tags[static_cast<int>(lv)], msg.c_str());
    });
    wiistero::WiisteroConfig cfg = makeConfig(backend);
#ifdef GD_TURN_CREDENTIALS_URL
    // Same short-lived Cloudflare TURN credentials the Phaser version gets from the turn-credentials Worker
    {
        std::string turnError;
        if (!turnIceServers(cfg, GD_TURN_CREDENTIALS_URL, cfg.ice.additionalServers, turnError)) {
            logNet("TURN credentials unavailable (%s), using STUN only", turnError.c_str());
        }
    }
#endif
    client_ = std::make_unique<wiistero::Client>(cfg);
    if (!client_->initialize()) {
        lastError_ = client_->lastError();
        if (lastError_.empty()) lastError_ = "Network init failed";
        client_.reset();
        startFailed_ = true;
        return false;
    }
    localUid = client_->userId();
    started_ = true;
    return true;
}

void Session::shutdown() {
    disconnect();
    if (client_) {
        client_->shutdown();
        client_.reset();
    }
    started_ = false;
}

void Session::clearCallbacks() {
    onLobbyUpdate = nullptr;
    onGameStart = nullptr;
    onRemotePlayerState = nullptr;
    onWorldSync = nullptr;
    onRoomSync = nullptr;
    onRemoteAttack = nullptr;
    onRemoteInteract = nullptr;
    onPeerJoined = nullptr;
    onPeerLeft = nullptr;
    onHostMigrated = nullptr;
    onPlayAgain = nullptr;
    onChatMessage = nullptr;
    onConnectionError = nullptr;
}

void Session::teardownRoom() {
    for (auto& u : unsubs_) {
        if (u) u();
    }
    unsubs_.clear();
    if (room_) {
        room_->leave();
        room_.reset();
    }
    for (auto& a : act_) a = wiistero::Action();
    relayAct_ = wiistero::Action();
    directPeers_.clear();
    lastSeen_.clear();
    seenRelay_.clear();
    seenRelayOrder_.clear();
    relaysUp_ = 0;
    lite_.clear();
}

void Session::disconnect() {
    teardownRoom();
    players.clear();
    mode = Mode::Solo;
    localPeerId = "local";
    inviteCode.clear();
    connectionError.clear();
    clearCallbacks();
}

void Session::startSolo(const std::string& name, const std::string& paletteId, const std::string& petId) {
    disconnect();
    mode = Mode::Solo;
    localPeerId = "local";
    localName = name.empty() ? "Wanderer" : name;
    localPaletteId = paletteId.empty() ? "lavender" : paletteId;
    localPetId = (petId == "none") ? "" : petId;
}

void Session::hostGame(const std::string& name, const std::string& paletteId, const std::string& petId) {
    disconnect();
    localName = name.empty() ? "Host" : name;
    localPaletteId = paletteId.empty() ? "lavender" : paletteId;
    localPetId = (petId == "none") ? "" : petId;
    backend = (g_save.settings().signalingBackend == 1) ? Backend::Mqtt : Backend::Nostr;
    mode = Mode::Host;
    inviteCode = newInviteCode();
    connectRoomAnyBackend(inviteCode, true);
}

void Session::joinGame(const std::string& code, const std::string& name, const std::string& paletteId, const std::string& petId) {
    disconnect();
    localName = name.empty() ? "Guest" : name;
    localPaletteId = paletteId.empty() ? "lavender" : paletteId;
    localPetId = (petId == "none") ? "" : petId;
    backend = (g_save.settings().signalingBackend == 1) ? Backend::Mqtt : Backend::Nostr;
    mode = Mode::Client;
    inviteCode = code;
    for (auto& c : inviteCode) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    connectRoomAnyBackend(inviteCode, false);
}

void Session::connectRoomAnyBackend(const std::string& code, bool isHost) {
    startFailed_ = false;
    connectRoom(code, isHost);
    if (room_ || connectionError.empty()) return;
    const std::string firstError = connectionError;
    const Backend first = backend;
    backend = (first == Backend::Mqtt) ? Backend::Nostr : Backend::Mqtt;
    connectRoom(code, isHost);
    if (room_ || connectionError.empty()) return;
    backend = first;
    connectionError = firstError;
}

void Session::switchBackend(Backend b) {
    if (mode == Mode::Solo || inviteCode.empty()) return;
    const bool isHost = (mode == Mode::Host);
    const Mode keepMode = mode;
    auto lobby = onLobbyUpdate;
    auto start = onGameStart;
    auto hostMig = onHostMigrated;
    auto err = onConnectionError;
    const std::string code = inviteCode;
    teardownRoom();
    players.clear();
    backend = b;
    mode = keepMode;
    inviteCode = code;
    onLobbyUpdate = lobby;
    onGameStart = start;
    onHostMigrated = hostMig;
    onConnectionError = err;
    connectRoom(code, isHost);
    if (onLobbyUpdate) onLobbyUpdate();
}

void Session::reportError(const std::string& msg) {
    logNet("ERROR %s", msg.c_str());
    connectionError = msg;
    if (onConnectionError) onConnectionError(msg);
    if (onLobbyUpdate) onLobbyUpdate();
}

Json Session::lobbyJson(const LobbyPlayer& p) const {
    Json j = Json::object();
    j.set("peerId", p.peerId);
    j.set("uid", p.uid);
    j.set("name", p.name);
    j.set("paletteId", p.paletteId);
    j.set("ready", p.ready);
    j.set("isHost", p.isHost);
    j.set("joinedAt", p.joinedAt);
    Lite::writeCaps(j, p.peerId == localPeerId ? localCaps() : p.caps);
    return j;
}

LobbyPlayer Session::lobbyFrom(const Json& j, const std::string& peerId) {
    LobbyPlayer p;
    p.peerId = peerId;
    p.uid = j.get("uid").asString("");
    p.name = j.get("name").asString("Player").substr(0, 24);
    p.paletteId = j.get("paletteId").asString("lavender");
    p.ready = j.get("ready").asBool(false);
    p.isHost = j.get("isHost").asBool(false);
    p.joinedAt = j.has("joinedAt") ? j.get("joinedAt").asInt(0) : 0;
    return p;
}

LobbyPlayer* Session::findPlayer(const std::string& peerId) {
    for (auto& p : players) {
        if (p.peerId == peerId) return &p;
    }
    return nullptr;
}

bool Session::hasDirectPeers() const {
    if (!directPeers_.empty()) return true;
    return room_ && !room_->getPeers().empty();
}

void Session::connectRoom(const std::string& code, bool isHost) {
    connectionError.clear();
    localJoinedAt = isHost ? 0 : epochMs();
    if (!ensureStarted()) {
        reportError("Network init failed: " + lastError_);
        return;
    }
    client_->setStrategy(
        backend == Backend::Mqtt ? wiistero::SignalingStrategy::MQTT : wiistero::SignalingStrategy::Nostr,
        relayUrls(backend)
    );
    room_ = client_->joinRoom("gd-" + code);
    if (!room_) {
        reportError("Could not join room " + code);
        return;
    }
    localPeerId = room_->getPeerId();
    logNet("JOIN_ROOM code=%s peerId=%s backend=%s isHost=%d", code.c_str(), localPeerId.c_str(),
           backend == Backend::Mqtt ? "mqtt" : "nostr", isHost ? 1 : 0);
    LobbyPlayer me;
    me.peerId = localPeerId;
    me.uid = localUid;
    me.name = localName;
    me.paletteId = localPaletteId;
    me.ready = isHost;
    me.isHost = isHost;
    me.joinedAt = localJoinedAt;
    players.push_back(me);
    setupRoom();
    sendChannel(CH_LOBBY, lobbyJson(me), "", true);
    nextHeartbeatMs_ = nowMs() + HEARTBEAT_INTERVAL_MS;
}

void Session::setupRoom() {
    for (int ch = 0; ch < CH_COUNT; ++ch) {
        if (ch == CH_PEER_LEFT) continue;
        act_[ch] = room_->makeAction(channelName(ch));
        act_[ch].onMessage([this, ch](const wiistero::Payload& p, const wiistero::PeerContext& ctx) {
            Json j;
            if (p.isJson()) j = p.json;
            else if (p.isText()) wiistero::Json::parse(p.text, j);
            dispatch(ch, j, ctx.peerId);
        });
    }
    relayAct_ = room_->makeAction("relay");
    relayAct_.onMessage([this](const wiistero::Payload& p, const wiistero::PeerContext& ctx) {
        if (p.isJson()) handleRelay(p.json, ctx.peerId);
    });
    unsubs_.push_back(room_->onPeerJoin([this](const wiistero::PeerEvent& e) { handlePeerJoin(e.peerId); }));
    unsubs_.push_back(room_->onPeerLeave([this](const wiistero::PeerEvent& e) { handlePeerLeaveRoom(e.peerId); }));
    unsubs_.push_back(room_->onError([this](const wiistero::ErrorInfo& e) {
        if (e.code == "relay-failed") reportError("Signaling relay error - check internet");
        else if (e.code == "peer-connect-failed") reportError("Peer connection failed across network");
    }));
    unsubs_.push_back(room_->onRelayState([this](const wiistero::RelayStateEvent& e) {
        logNet("RELAY %s %s", wiistero::toString(e.state), e.url.c_str());
        if (e.state == wiistero::RelayState::Connected) relaysUp_++;
        else if (e.state == wiistero::RelayState::Disconnected || e.state == wiistero::RelayState::Failed) {
            relaysUp_ = std::max(0, relaysUp_ - 1);
        }
        if (onLobbyUpdate) onLobbyUpdate();
    }));
}

void Session::update() {
    if (client_) client_->update();
    if (room_ && mode != Mode::Solo && nowMs() >= nextHeartbeatMs_) {
        nextHeartbeatMs_ = nowMs() + HEARTBEAT_INTERVAL_MS;
        heartbeat();
    }
}

bool Session::markSeenRelay(const std::string& id) {
    if (seenRelay_.count(id)) return false;
    seenRelay_.insert(id);
    seenRelayOrder_.push_back(id);
    if (seenRelayOrder_.size() > 600) {
        seenRelay_.erase(seenRelayOrder_.front());
        seenRelayOrder_.erase(seenRelayOrder_.begin());
    }
    return true;
}

void Session::sendRelay(int ch, const Json& data, const std::string& to, const std::string& from, const std::string& excludePeer,
                        bool directCopy) {
    if (!relayAct_.valid() || directPeers_.empty()) return;
    const std::vector<std::string> targets = Lite::relayTargets(localPeerId, false, directPeers_, Lite::capsOf(players, localPeerId),
                                                                from, to, excludePeer, directCopy);
    if (targets.empty()) return;
    char idbuf[96];
    std::snprintf(idbuf, sizeof(idbuf), "%s_%d_%lld", from.c_str(), ++relaySeq_, (long long)epochMs());
    const std::string id = idbuf;
    markSeenRelay(id);
    Json env = Json::object();
    env.set("id", id);
    env.set("from", from);
    env.set("to", to);
    env.set("ttl", 3);
    env.set("ch", channelName(ch));
    env.set("data", data);
    for (const auto& dp : targets) relayAct_.sendTo(dp, env);
}

// Others route relayed messages by who is directly connected to whom
Lite::Caps Session::localCaps() const {
    Lite::Caps c;
    c.hasLinks = true;
    c.links.assign(directPeers_.begin(), directPeers_.end());
    return c;
}

void Session::announceLinks() {
    if (LobbyPlayer* me = self()) sendChannel(CH_LOBBY, lobbyJson(*me), "", true);
}

// Full-rate peers get `data` as before; lite peers (the DS) their own trimmed, paced copy
void Session::sendFeed(int ch, const Json& data) {
    if (!room_ || !act_[ch].valid()) return;
    const Lite::Feed feed = ch == CH_PSTATE ? Lite::Feed::player
                            : ch == CH_RSYNC ? Lite::Feed::room
                            : ch == CH_WSYNC ? Lite::Feed::world
                                             : Lite::Feed::none; // lite peers draw no remote attacks
    const bool split = Lite::sendSplit(
        lite_, feed, act_[ch], data, players, localPeerId, directPeers_, nowMs(),
        [&](const std::string& to) { sendRelay(ch, data, to, localPeerId, ""); },
        [&](const std::string& to, const Json& out) { sendChannel(ch, out, to, false); });
    if (!split) sendChannel(ch, data, "", false);
}

void Session::sendRelayPeerLeft(const std::string& leftId, const std::string& excludePeer) {
    sendRelay(CH_PEER_LEFT, Json(leftId), "*", localPeerId, excludePeer);
}

void Session::sendChannel(int ch, const Json& data, const std::string& target, bool alwaysRelayBroadcast) {
    if (!room_ || !act_[ch].valid()) return;
    if (!target.empty()) {
        if (directPeers_.count(target)) act_[ch].sendTo(target, data);
        else sendRelay(ch, data, target, localPeerId, "");
        return;
    }
    act_[ch].send(data);
    if (alwaysRelayBroadcast || players.size() > directPeers_.size() + 1) sendRelay(ch, data, "*", localPeerId, "", true);
}

void Session::broadcastLobbySelf(bool ready) {
    LobbyPlayer* me = self();
    if (!me) return;
    me->name = localName;
    me->paletteId = localPaletteId;
    me->ready = ready;
    me->isHost = (mode == Mode::Host);
    me->joinedAt = localJoinedAt;
    sendChannel(CH_LOBBY, lobbyJson(*me), "", true);
    if (onLobbyUpdate) onLobbyUpdate();
}

void Session::broadcastStart(uint32_t seed, int levelIndex) {
    if (mode != Mode::Host) return;
    Json j = Json::object();
    j.set("seed", static_cast<int64_t>(seed));
    j.set("levelIndex", levelIndex);
    sendChannel(CH_START, j, "", true);
}

void Session::sendStartToPeer(const std::string& peer, uint32_t seed, int levelIndex, const Json* restorePlayer) {
    if (mode != Mode::Host) return;
    Json j = Json::object();
    j.set("seed", static_cast<int64_t>(seed));
    j.set("levelIndex", levelIndex);
    if (restorePlayer) j.set("restorePlayer", *restorePlayer);
    sendChannel(CH_START, j, peer, true);
}

void Session::broadcastPlayerState(const Json& state) {
    if (mode != Mode::Solo) sendFeed(CH_PSTATE, state);
}

void Session::broadcastWorldSync(const Json& sync) {
    if (mode != Mode::Host) return;
    Json out = sync;
    Json roster = Json::array();
    for (const auto& p : players) roster.push(lobbyJson(p));
    out.set("lobbyPlayers", roster);
    sendFeed(CH_WSYNC, out);
}

void Session::broadcastRoomSync(const Json& sync) {
    if (mode != Mode::Solo) sendFeed(CH_RSYNC, sync);
}

void Session::broadcastAttack(const Json& ev) {
    if (mode != Mode::Solo) sendFeed(CH_ATTACK, ev);
}

void Session::broadcastInteract(const Json& ev) {
    if (mode != Mode::Solo) sendChannel(CH_INTERACT, ev, "", false);
}

void Session::broadcastPlayAgain() {
    if (mode != Mode::Host) return;
    for (auto& p : players) p.ready = p.isHost;
    Json j = Json::object();
    j.set("ts", epochMs());
    sendChannel(CH_PLAYAGAIN, j, "", true);
}

void Session::broadcastChat(const std::string& text) {
    if (mode == Mode::Solo || text.empty()) return;
    Json j = Json::object();
    j.set("sender", localName);
    j.set("text", text.substr(0, 48));
    j.set("ts", epochMs());
    sendChannel(CH_CHAT, j, "", true);
}

void Session::dispatch(int ch, const Json& data, const std::string& from) {
    lastSeen_[from] = nowMs();
    switch (ch) {
        case CH_LOBBY: logNet("RX lobby from=%s", from.c_str()); handleLobby(data, from); break;
        case CH_START:
            logNet("RX start from=%s", from.c_str());
            if (onGameStart) {
                const Json* restore = data.has("restorePlayer") ? &data.get("restorePlayer") : nullptr;
                onGameStart(static_cast<uint32_t>(data.get("seed").asInt(0)), (int)data.get("levelIndex").asInt(0), restore);
            }
            break;
        case CH_PSTATE:
            lite_.seePlayerState(from, data);
            if (onRemotePlayerState) onRemotePlayerState(data, from);
            break;
        case CH_WSYNC:
            if (mode == Mode::Client) {
                if (data.has("lobbyPlayers")) syncRosterFromHost(data.get("lobbyPlayers"));
                if (onWorldSync) onWorldSync(data);
            }
            break;
        case CH_RSYNC:
            if (onRoomSync) onRoomSync(data, from);
            break;
        case CH_ATTACK:
            logNet("RX attack from=%s weapon=%s", from.c_str(), data.get("weaponId").asString("").c_str());
            if (onRemoteAttack) onRemoteAttack(data, from);
            break;
        case CH_INTERACT:
            logNet("RX interact from=%s kind=%s", from.c_str(), data.get("kind").asString("").c_str());
            if (onRemoteInteract) onRemoteInteract(data, from);
            break;
        case CH_PLAYAGAIN:
            logNet("RX playagain from=%s", from.c_str());
            for (auto& p : players) p.ready = p.isHost;
            if (onPlayAgain) onPlayAgain();
            break;
        case CH_CHAT:
            logNet("RX chat from=%s text=%s", from.c_str(), data.get("text").asString("").c_str());
            if (onChatMessage) onChatMessage(data.get("sender").asString("Player"), data.get("text").asString(""));
            break;
        case CH_PEER_LEFT: {
            const std::string leftId = data.asString("");
            if (!leftId.empty() && leftId != localPeerId && !directPeers_.count(leftId) && findPlayer(leftId)) {
                handlePeerLeave(leftId);
            }
            break;
        }
        default: break;
    }
}

void Session::handleLobby(const Json& info, const std::string& from) {
    lastSeen_[from] = nowMs();
    if (from == localPeerId) return;
    if (static_cast<int>(players.size()) >= MAX_PLAYERS && !findPlayer(from)) return;
    LobbyPlayer full = lobbyFrom(info, from);
    LobbyPlayer* existing = findPlayer(from);
    const bool isNew = (existing == nullptr);
    if (existing) full.caps = existing->caps;
    Lite::readCaps(info, full.caps);
    if (existing) *existing = full;
    else players.push_back(full);

    LobbyPlayer* me = self();
    if (me && info.get("paletteId").asString("") == me->paletteId && (mode != Mode::Host && (full.isHost || localPeerId > from))) {
        std::vector<std::string> used;
        for (const auto& p : players) used.push_back(p.paletteId);
        localPaletteId = Data::pickRandomPaletteId(used);
        me->paletteId = localPaletteId;
        sendChannel(CH_LOBBY, lobbyJson(*me), "", true);
    }

    if (isNew) {
        if (onPeerJoined) onPeerJoined(from, full);
        if (directPeers_.count(from) && directPeers_.size() > 1) {
            sendRelay(CH_LOBBY, lobbyJson(full), "*", from, from);
        }
    }
    if (onLobbyUpdate) onLobbyUpdate();
}

void Session::handleRelay(const Json& env, const std::string& ctxPeer) {
    lastSeen_[ctxPeer] = nowMs();
    const std::string id = env.get("id").asString("");
    if (id.empty() || !markSeenRelay(id)) return;
    const std::string from = env.get("from").asString("");
    const std::string to = env.get("to").asString("");
    if (from == localPeerId) return;
    const std::string chName = env.get("ch").asString("");
    const int ttl = static_cast<int>(env.get("ttl").asInt(0));

    if (to == localPeerId || to == "*") {
        for (int ch = 0; ch < CH_COUNT; ++ch) {
            if (chName == channelName(ch)) {
                dispatch(ch, env.get("data"), from);
                break;
            }
        }
    }

    if (to != localPeerId && ttl > 1 && relayAct_.valid()) {
        Json next = env;
        next.set("ttl", ttl - 1);
        for (const auto& dp : Lite::relayTargets(localPeerId, false, directPeers_, Lite::capsOf(players, localPeerId), from, to,
                                                 ctxPeer, false)) {
            if (dp != from) relayAct_.sendTo(dp, next);
        }
    }
}

void Session::handlePeerJoin(const std::string& peerId) {
    logNet("PEER_JOIN %s", peerId.c_str());
    directPeers_.insert(peerId);
    lastSeen_[peerId] = nowMs();
    connectionError.clear();
    announceLinks();
    for (const auto& p : players) {
        if (p.peerId != localPeerId && p.peerId != peerId) {
            sendRelay(CH_LOBBY, lobbyJson(p), peerId, p.peerId, "");
        }
    }
    if (onLobbyUpdate) onLobbyUpdate();
}

void Session::handlePeerLeaveRoom(const std::string& peerId) {
    directPeers_.erase(peerId);
    if (!directPeers_.empty()) sendRelayPeerLeft(peerId, peerId);
    handlePeerLeave(peerId);
    announceLinks();
}

void Session::syncRosterFromHost(const Json& lobbyPlayers) {
    const int64_t now = nowMs();
    std::set<std::string> hostRoster;
    for (const Json& lp : lobbyPlayers.items()) {
        const std::string pid = lp.get("peerId").asString("");
        if (pid.empty()) continue;
        hostRoster.insert(pid);
        if (pid == localPeerId) continue;
        lastSeen_[pid] = now;
        if (LobbyPlayer* ex = findPlayer(pid)) {
            LobbyPlayer f = lobbyFrom(lp, pid);
            ex->isHost = f.isHost;
            ex->name = f.name;
            ex->paletteId = f.paletteId;
            ex->ready = f.ready;
            Lite::readCaps(lp, ex->caps);
        } else if (static_cast<int>(players.size()) < MAX_PLAYERS) {
            players.push_back(lobbyFrom(lp, pid));
            Lite::readCaps(lp, players.back().caps);
        }
    }
    std::vector<std::string> gone;
    for (const auto& p : players) {
        if (p.peerId != localPeerId && !hostRoster.count(p.peerId) && !directPeers_.count(p.peerId)) gone.push_back(p.peerId);
    }
    for (const auto& g : gone) handlePeerLeave(g);
}

void Session::handlePeerLeave(const std::string& peerId) {
    LobbyPlayer leavingCopy;
    bool had = false;
    if (LobbyPlayer* p = findPlayer(peerId)) {
        leavingCopy = *p;
        had = true;
    }
    players.erase(
        std::remove_if(players.begin(), players.end(), [&](const LobbyPlayer& p) { return p.peerId == peerId; }),
        players.end()
    );
    lastSeen_.erase(peerId);
    directPeers_.erase(peerId);
    lite_.forget(peerId);
    if (onPeerLeft) onPeerLeft(peerId, had ? &leavingCopy : nullptr);

    if (had && leavingCopy.isHost && !players.empty()) {
        std::vector<LobbyPlayer*> cand;
        for (auto& p : players) cand.push_back(&p);
        std::sort(cand.begin(), cand.end(), [](const LobbyPlayer* a, const LobbyPlayer* b) {
            if (a->joinedAt != b->joinedAt) return a->joinedAt < b->joinedAt;
            return a->peerId < b->peerId;
        });
        LobbyPlayer* newHost = cand.front();
        for (auto* p : cand) p->isHost = (p == newHost);
        newHost->ready = true;
        const bool isLocal = (newHost->peerId == localPeerId);
        if (isLocal) {
            mode = Mode::Host;
            sendChannel(CH_LOBBY, lobbyJson(*newHost), "", true);
        }
        if (onHostMigrated) onHostMigrated(newHost->peerId, isLocal);
    }
    if (onLobbyUpdate) onLobbyUpdate();
}

void Session::heartbeat() {
    if (!room_) return;
    const int64_t now = nowMs();
    bool linksChanged = false;
    for (const auto& peerId : room_->getPeers()) {
        linksChanged |= directPeers_.insert(peerId).second;
        if (!findPlayer(peerId)) {
            if (LobbyPlayer* me = self()) sendChannel(CH_LOBBY, lobbyJson(*me), peerId, false);
        }
        room_->ping(peerId, [this, peerId](const wiistero::Status& st, uint32_t) {
            if (st.ok) lastSeen_[peerId] = nowMs();
        }, 2500);
    }
    std::vector<std::string> stale;
    for (const auto& peerId : directPeers_) {
        if (peerId == localPeerId) continue;
        auto it = lastSeen_.find(peerId);
        const int64_t last = (it == lastSeen_.end()) ? now : it->second;
        if (now - last > PEER_STALE_TIMEOUT_MS && findPlayer(peerId)) stale.push_back(peerId);
    }
    for (const auto& s : stale) {
        directPeers_.erase(s);
        handlePeerLeave(s);
    }
    if (linksChanged || !stale.empty()) announceLinks();
}

} // namespace Net
