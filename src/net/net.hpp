#pragma once
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>
#include "lite_feed.hpp"
#include "wiistero/wiistero.hpp"

namespace Net {

using Json = wiistero::Json;

enum class Mode : uint8_t { Solo = 0, Host, Client };
enum class Backend : uint8_t { Nostr = 0, Mqtt };

inline constexpr int MAX_PLAYERS = 4;

struct LobbyPlayer {
    std::string peerId;
    std::string uid;
    std::string name;
    std::string paletteId;
    bool ready = false;
    bool isHost = false;
    int64_t joinedAt = 0;
    Lite::Caps caps;
};

class Session {
public:
    Mode mode = Mode::Solo;
    Backend backend = Backend::Nostr;
    std::string inviteCode;
    std::string localPeerId = "local";
    std::string localUid;
    std::string localName = "Wanderer";
    std::string localPaletteId = "lavender";
    std::string localPetId;
    int64_t localJoinedAt = 0;
    std::vector<LobbyPlayer> players;
    std::string connectionError;

    bool ensureStarted();
    const std::string& lastError() const { return lastError_; }

    void startSolo(const std::string& name, const std::string& paletteId, const std::string& petId);
    void hostGame(const std::string& name, const std::string& paletteId, const std::string& petId);
    void joinGame(const std::string& code, const std::string& name, const std::string& paletteId, const std::string& petId);
    void switchBackend(Backend b);
    void disconnect();
    void shutdown();
    void update();
    bool inRoom() const { return room_ != nullptr; }

    LobbyPlayer* findPlayer(const std::string& peerId);
    LobbyPlayer* self() { return findPlayer(localPeerId); }
    bool isHost() const { return mode == Mode::Host; }
    bool hasDirectPeers() const;
    bool isDirectPeer(const std::string& id) const { return directPeers_.count(id) != 0; }
    int relayCount() const { return relaysUp_; }
    static std::string newInviteCode();
    static bool validInviteCode(const std::string& code);

    void broadcastLobbySelf(bool ready);
    void broadcastStart(uint32_t seed, int levelIndex);
    void sendStartToPeer(const std::string& peer, uint32_t seed, int levelIndex, const Json* restorePlayer);
    void broadcastPlayerState(const Json& state);
    void broadcastWorldSync(const Json& sync);
    void broadcastRoomSync(const Json& sync);
    void broadcastAttack(const Json& ev);
    void broadcastInteract(const Json& ev);
    void broadcastPlayAgain();
    void broadcastChat(const std::string& text);

    std::function<void()> onLobbyUpdate;
    std::function<void(uint32_t seed, int levelIndex, const Json* restorePlayer)> onGameStart;
    std::function<void(const Json& state, const std::string& fromPeer)> onRemotePlayerState;
    std::function<void(const Json& sync)> onWorldSync;
    std::function<void(const Json& sync, const std::string& fromPeer)> onRoomSync;
    std::function<void(const Json& ev, const std::string& fromPeer)> onRemoteAttack;
    std::function<void(const Json& ev, const std::string& fromPeer)> onRemoteInteract;
    std::function<void(const std::string& peerId, const LobbyPlayer& info)> onPeerJoined;
    std::function<void(const std::string& peerId, const LobbyPlayer* leaving)> onPeerLeft;
    std::function<void(const std::string& newHostPeerId, bool isLocalNewHost)> onHostMigrated;
    std::function<void()> onPlayAgain;
    std::function<void(const std::string& sender, const std::string& text)> onChatMessage;
    std::function<void(const std::string& message)> onConnectionError;

private:
    enum Channel { CH_LOBBY, CH_START, CH_PSTATE, CH_WSYNC, CH_RSYNC, CH_ATTACK, CH_INTERACT, CH_PLAYAGAIN, CH_CHAT, CH_PEER_LEFT, CH_COUNT };
    static const char* channelName(int ch);

    bool started_ = false;
    bool startFailed_ = false;
    std::string overrideNostrRelays_;
    std::string overrideMqttBrokers_;
    bool verifyTls_ = true;
    bool verboseLog_ = false;

    wiistero::WiisteroConfig makeConfig(Backend b) const;
    void connectRoomAnyBackend(const std::string& code, bool isHost);
    std::string lastError_;
    std::unique_ptr<wiistero::Client> client_;
    std::shared_ptr<wiistero::Room> room_;
    wiistero::Action act_[CH_COUNT];
    wiistero::Action relayAct_;
    std::vector<wiistero::Unsubscribe> unsubs_;
    std::set<std::string> directPeers_;
    std::map<std::string, int64_t> lastSeen_;
    std::set<std::string> seenRelay_;
    std::vector<std::string> seenRelayOrder_;
    int relaySeq_ = 0;
    int relaysUp_ = 0;
    int64_t nextHeartbeatMs_ = 0;

    Lite::Sender lite_; // paces what lite peers (the DS) get from us
    Lite::Caps localCaps() const;
    void announceLinks();
    void sendFeed(int ch, const Json& data);

    void loadNetOverrides();
    void connectRoom(const std::string& code, bool isHost);
    void setupRoom();
    int64_t nowMs() const;
    int64_t epochMs() const;
    Json lobbyJson(const LobbyPlayer& p) const;
    static LobbyPlayer lobbyFrom(const Json& j, const std::string& peerId);
    void sendChannel(int ch, const Json& data, const std::string& target, bool alwaysRelayBroadcast);
    void sendRelay(int ch, const Json& data, const std::string& to, const std::string& from, const std::string& excludePeer,
                   bool directCopy = false);
    void sendRelayPeerLeft(const std::string& leftId, const std::string& excludePeer);
    bool markSeenRelay(const std::string& id);
    void dispatch(int ch, const Json& data, const std::string& fromPeer);
    void handleLobby(const Json& info, const std::string& fromPeer);
    void handleRelay(const Json& env, const std::string& ctxPeer);
    void handlePeerJoin(const std::string& peerId);
    void handlePeerLeaveRoom(const std::string& peerId);
    void handlePeerLeave(const std::string& peerId);
    void syncRosterFromHost(const Json& lobbyPlayers);
    void heartbeat();
    void clearCallbacks();
    void teardownRoom();
    std::vector<std::string> relayUrls(Backend b) const;
    void reportError(const std::string& msg);
};

extern Session g_net;

} // namespace Net

using Net::g_net;
