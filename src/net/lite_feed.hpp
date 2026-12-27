#pragma once
// Low-bandwidth "lite" feed for slow peers (the Nintendo DS) and relay routing that spares peers which prefer not to
// forward. This file is identical in every C++ port and mirrors the Phaser version's systems/LiteFeed.ts.
//
// Everything is additive: action names and message shapes are unchanged, so builds without it keep working.
// Lobby fields: links (this peer's direct connections), noRelay (would rather not forward relayed messages) and
// lite { pstateMs, rsyncMs, wsyncMs, sync } (send me less, this often; bump sync to ask for the whole floor again).
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>
#include "wiistero/wiistero.hpp"

namespace Net {
namespace Lite {

using Json = wiistero::Json;

struct Profile {
    bool lite = false;
    int pstateMs = 150;
    int rsyncMs = 150;
    int wsyncMs = 1000;
    int64_t sync = 0;
};

struct Caps {
    Profile profile;
    bool noRelay = false;
    bool hasLinks = false;
    std::vector<std::string> links;
    bool linked(const std::string& id) const { return hasLinks && std::find(links.begin(), links.end(), id) != links.end(); }
};

inline int clampedMs(const Json& v, int fallback, int lo, int hi) {
    return std::max(lo, std::min(hi, (int)v.asInt(fallback)));
}

// Updates only the fields the lobby message carries: peers running older builds relay other players' info without them.
inline void readCaps(const Json& lobby, Caps& c) {
    if (lobby.has("links")) {
        c.hasLinks = true;
        c.links.clear();
        for (const Json& l : lobby.get("links").items()) {
            if (l.isString()) c.links.push_back(l.asString());
        }
    }
    if (lobby.has("noRelay")) c.noRelay = lobby.get("noRelay").asBool(false);
    if (lobby.has("lite")) {
        const Json& l = lobby.get("lite");
        c.profile.lite = l.isObject();
        c.profile.pstateMs = clampedMs(l.get("pstateMs"), 150, 50, 1000);
        c.profile.rsyncMs = clampedMs(l.get("rsyncMs"), 150, 50, 1000);
        c.profile.wsyncMs = clampedMs(l.get("wsyncMs"), 1000, 250, 5000);
        c.profile.sync = l.get("sync").asInt(0);
    }
}

inline void writeCaps(Json& lobby, const Caps& c) {
    if (c.hasLinks) {
        Json links = Json::array();
        for (const auto& l : c.links) links.push(l);
        lobby.set("links", links);
    }
    if (c.noRelay) lobby.set("noRelay", true);
    if (c.profile.lite) {
        Json l = Json::object();
        l.set("pstateMs", c.profile.pstateMs);
        l.set("rsyncMs", c.profile.rsyncMs);
        l.set("wsyncMs", c.profile.wsyncMs);
        l.set("sync", c.profile.sync);
        lobby.set("lite", l);
    }
}

// Which direct peers get a relay envelope for `to` ("*" = everyone) sent by `from`. `peers` holds every other known player.
// A peer that prefers not to relay only gets one (or forwards one) when somebody has no other path to the sender.
// directCopy: the sender also broadcasts the message directly, so its own direct peers already have it.
inline std::vector<std::string> relayTargets(const std::string& me, bool meNoRelay, const std::set<std::string>& direct,
                                             const std::map<std::string, Caps>& peers, const std::string& from,
                                             const std::string& to, const std::string& exclude, bool directCopy) {
    if (to != "*" && direct.count(to)) return { to };
    auto caps = [&](const std::string& id) -> const Caps* {
        auto it = peers.find(id);
        return it == peers.end() ? nullptr : &it->second;
    };
    auto relays = [&](const std::string& id) {
        const Caps* c = caps(id);
        return !c || !c->noRelay;
    };
    auto reaches = [&](const std::string& a, const std::string& b) {
        const Caps* c = caps(a);
        return c && c->linked(b);
    };
    std::vector<std::string> cands, dests, out;
    for (const auto& d : direct) {
        if (d != exclude && d != from) cands.push_back(d);
    }
    if (to != "*") {
        dests.push_back(to);
    } else {
        for (const auto& kv : peers) {
            if (kv.first != from) dests.push_back(kv.first);
        }
    }
    // Is `d` served by somebody who relays anyway (not counting `me` when we are the one asking to be spared)?
    auto servedWithout = [&](const std::string& d, const std::string& self) {
        if (from == me) {
            if (direct.count(d)) return true;
            for (const auto& c : cands) {
                if (c != self && relays(c) && reaches(c, d)) return true;
            }
            return false;
        }
        if (reaches(d, from)) return true;
        for (const auto& kv : peers) {
            const std::string& c = kv.first;
            if (c != self && c != me && c != from && c != d && !kv.second.noRelay && kv.second.linked(from) && kv.second.linked(d)) {
                return true;
            }
        }
        return false;
    };
    if (meNoRelay && from != me) { // forwarding for somebody else: only where nobody else can
        for (const auto& t : cands) {
            const Caps* tc = caps(t);
            for (const auto& d : dests) {
                if (servedWithout(d, me)) continue;
                if (t == d || (relays(t) && (!tc || !tc->hasLinks || tc->linked(d)))) {
                    out.push_back(t);
                    break;
                }
            }
        }
        return out;
    }
    for (const auto& c : cands) {
        if (relays(c)) out.push_back(c);
    }
    for (const auto& n : cands) {
        if (relays(n)) continue;
        const Caps* nc = caps(n);
        for (const auto& d : dests) {
            bool need;
            if (d == n) {
                need = from == me ? !directCopy : !reaches(n, from);
            } else {
                need = !servedWithout(d, n) && std::find(out.begin(), out.end(), d) == out.end() &&
                       (!nc || !nc->hasLinks || nc->linked(d));
            }
            if (need) {
                out.push_back(n);
                break;
            }
        }
    }
    return out;
}

// ---------------------------------------------------------------- trimming

inline Json rounded(const Json& v) {
    if (v.isNumber()) return Json(std::round(v.asNumber() * 100.0) / 100.0);
    if (v.isArray()) {
        Json a = Json::array();
        for (const Json& i : v.items()) a.push(rounded(i));
        return a;
    }
    if (v.isObject()) {
        Json o = Json::object();
        for (const auto& m : v.members()) o.set(m.first, rounded(m.second));
        return o;
    }
    return v;
}

inline void keep(const Json& src, Json& dst, const char* key) {
    if (const Json* v = src.find(key)) dst.set(key, rounded(*v));
}
inline void keepInt(const Json& src, Json& dst, const char* key, bool skipZero = false) {
    const Json* v = src.find(key);
    if (!v || !v->isNumber()) return;
    const int64_t n = (int64_t)std::llround(v->asNumber());
    if (n != 0 || !skipZero) dst.set(key, n);
}
inline void keepTrue(const Json& src, Json& dst, const char* key) {
    if (src.get(key).asBool(false)) dst.set(key, true);
}

inline Json trimShots(const Json& list, size_t max = 24) {
    Json out = Json::array();
    for (const Json& p : list.items()) {
        if (out.size() >= max) break;
        Json o = Json::object();
        keep(p, o, "uid");
        for (const char* k : { "x", "y" }) keepInt(p, o, k);
        for (const char* k : { "vx", "vy" }) keepInt(p, o, k, true);
        if (p.get("color").asInt(0xffffff) != 0xffffff) keep(p, o, "color");
        if (p.get("damage").asNumber(1) != 1) keep(p, o, "damage");
        if (p.get("textureKey").asString("proj_orb") != "proj_orb") keep(p, o, "textureKey");
        if (p.get("scale").asNumber(1) != 1) keep(p, o, "scale");
        if (p.get("spinSpeed").asNumber(0) != 0) keep(p, o, "spinSpeed");
        for (const char* k : { "burns", "rotateToVelocity", "fromPlayer", "starBomb" }) keepTrue(p, o, k);
        out.push(o);
    }
    return out;
}

// The inventory is left out: a lite peer doesn't draw it. Own shots only go to lite peers in the same room (`shots`).
// Fields at the receiver's defaults are left out too. `t` (the sender's clock, ms) lets the receiver drop old states.
inline Json trimPlayerState(const Json& s, int64_t sentAt, bool shots = false) {
    Json o = Json::object();
    o.set("lite", 1);
    o.set("t", sentAt);
    if (shots) {
        o.set("projectiles", trimShots(s.get("projectiles"), 16));
        keep(s, o, "skeletons");
    }
    if (s.has("inventory")) { // boss supply drops count held items
        int held = 0;
        for (const Json& it : s.get("inventory").items()) held += it.isObject() ? 1 : 0;
        o.set("held", held);
    }
    for (const char* k : { "gx", "gy", "x", "y", "vgx", "vgy" }) keepInt(s, o, k);
    for (const char* k : { "vx", "vy", "downedTimerMs" }) keepInt(s, o, k, true);
    for (const char* k : { "hp", "maxHp", "shield" }) keep(s, o, k);
    for (const char* k : { "downed", "dodging", "flipX", "chilled" }) keepTrue(s, o, k);
    if (s.get("animState").asString("idle") != "idle") keep(s, o, "animState");
    Json st = Json::array();
    for (const Json& e : s.get("statusEffects").items()) {
        Json t = Json::object();
        keep(e, t, "id");
        keepInt(e, t, "remainingMs");
        keep(e, t, "isPositive");
        st.push(t);
    }
    if (st.size()) o.set("statusEffects", st);
    return o;
}

inline Json trimRoomSync(const Json& s, int64_t sentAt) {
    Json o = Json::object();
    o.set("lite", 1);
    o.set("t", sentAt);
    for (const char* k : { "gx", "gy", "cleared", "doorsLocked", "bossDefeated" }) keep(s, o, k);
    Json enemies = Json::array();
    for (const Json& e : s.get("enemies").items()) {
        Json t = Json::object();
        keep(e, t, "uid");
        keepInt(e, t, "x");
        keepInt(e, t, "y");
        keepInt(e, t, "vx", true);
        keepInt(e, t, "vy", true);
        keep(e, t, "hp");
        if (!e.get("alive").asBool(true)) t.set("alive", false);
        for (const char* k : { "slowedMs", "burningMs", "frostSlowMs", "windSlowMs", "frozenMs", "bubbledMs", "timeFrozenMs" }) {
            keepInt(e, t, k, true);
        }
        keep(e, t, "tn");
        enemies.push(t);
    }
    o.set("enemies", enemies);
    o.set("projectiles", trimShots(s.get("projectiles")));
    keep(s, o, "fx");
    return o;
}

// One room of a world sync. Dead enemies are dropped (a missing enemy is dead to the receiver); loot is kept whole.
inline Json trimRoomState(const Json& rs) {
    Json o = Json::object();
    for (const auto& m : rs.members()) {
        if (m.first == "enemies") {
            Json list = Json::array();
            for (const Json& e : m.second.items()) {
                if (!e.get("alive").asBool(true)) continue;
                Json t = Json::object();
                keep(e, t, "uid");
                keepInt(e, t, "x");
                keepInt(e, t, "y");
                keep(e, t, "hp");
                list.push(t);
            }
            o.set(m.first, list);
        } else {
            o.set(m.first, rounded(m.second));
        }
    }
    return o;
}

// What must change for a room to be worth sending again: everything except enemy positions
inline std::string roomSignature(const Json& room) {
    std::string out;
    for (const auto& m : room.members()) {
        if (m.first == "enemies") {
            for (const Json& e : m.second.items()) {
                e.get("uid").dump(out);
                e.get("hp").dump(out);
            }
        } else {
            out += m.first;
            m.second.dump(out);
        }
    }
    return out;
}

// ---------------------------------------------------------------- per-peer pacing

// Decides what each lite peer gets and when. Feed it every received pstate so it knows which room peers are in.
class Sender {
public:
    void clear() { peers_.clear(); }
    void forget(const std::string& peer) { peers_.erase(peer); }

    void seePlayerState(const std::string& peer, const Json& state, int64_t now) {
        Peer& p = peers_[peer];
        p.heardAt = now;
        // A downed player watching another room sends it as vgx / vgy: feed that room
        const int gx = (int)state.get("vgx").asInt(state.get("gx").asInt(-1)), gy = (int)state.get("vgy").asInt(state.get("gy").asInt(-1));
        if (gx != p.gx || gy != p.gy) {
            p.gx = gx;
            p.gy = gy;
            p.roomNow = p.floorNow = true;
        }
    }

    // Room, HP and downed changes go out at once; otherwise pstateMs in the peer's room, at most 1/s elsewhere.
    bool playerState(const std::string& peer, const Profile& prof, const Json& state, int64_t now, Json& out) {
        Peer& p = peers_[peer];
        if (quiet(p, now)) return false;
        std::string key;
        for (const char* k : { "gx", "gy", "downed", "hp", "shield" }) state.get(k).dump(key);
        const bool same = p.gx < 0 || (state.get("gx").asInt(-1) == p.gx && state.get("gy").asInt(-1) == p.gy);
        const int interval = same ? prof.pstateMs : std::max(prof.pstateMs, 1000);
        if (key == p.pstateKey && now - p.pstateAt < interval - kSlackMs) return false;
        p.pstateKey = key;
        p.pstateAt = now;
        out = trimPlayerState(state, now, same);
        return true;
    }

    // Attacks and item effects, only in the peer's room
    bool attack(const std::string& peer, const Json& ev, int64_t now, Json& out) {
        Peer& p = peers_[peer];
        if (quiet(p, now) || (p.gx >= 0 && (ev.get("gx").asInt(-1) != p.gx || ev.get("gy").asInt(-1) != p.gy))) return false;
        out = Json::object();
        out.set("lite", 1);
        out.set("t", now);
        for (const auto& m : ev.members()) out.set(m.first, rounded(m.second));
        return true;
    }

    // Only the room the peer is in; door / clear / enemy count changes and room entry go out at once.
    bool roomSync(const std::string& peer, const Profile& prof, const Json& sync, int64_t now, Json& out) {
        Peer& p = peers_[peer];
        if (quiet(p, now) || sync.get("gx").asInt(-1) != p.gx || sync.get("gy").asInt(-1) != p.gy) return false;
        std::string key;
        for (const char* k : { "gx", "gy", "cleared", "doorsLocked", "bossDefeated" }) sync.get(k).dump(key);
        key += std::to_string(sync.get("enemies").size());
        if (!p.roomNow && key == p.rsyncKey && now - p.rsyncAt < prof.rsyncMs - kSlackMs) return false;
        p.roomNow = false;
        p.rsyncKey = key;
        p.rsyncAt = now;
        out = trimRoomSync(sync, now);
        return true;
    }

    // The whole floor on a new floor or when the peer asks; afterwards its room plus rooms that changed.
    bool worldSync(const std::string& peer, const Profile& prof, const Json& sync, int64_t now, Json& out) {
        Peer& p = peers_[peer];
        std::string floor = sync.get("levelIndex").dump() + ":" + sync.get("floorSeed").dump();
        const bool full = floor != p.floor || prof.sync != p.sync;
        if (!full && !p.floorNow && now - p.wsyncAt < prof.wsyncMs - kSlackMs) return false;
        p.floor = floor;
        p.sync = prof.sync;
        p.floorNow = false;
        p.wsyncAt = now;
        if (full) p.rooms.clear();

        out = Json::object();
        out.set("lite", 1);
        for (const char* k : { "levelIndex", "floorSeed", "modifier", "hostGx", "hostGy" }) keep(sync, out, k);
        out.set("players", Json::array());
        if (const Json* roster = sync.find("lobbyPlayers")) {
            std::string r = roster->dump();
            if (full || r != p.roster || now - p.rosterAt >= 5000) {
                p.roster = r;
                p.rosterAt = now;
                out.set("lobbyPlayers", *roster);
            }
        }
        if (sync.has("projectiles") && sync.get("hostGx").asInt(-1) == p.gx && sync.get("hostGy").asInt(-1) == p.gy) {
            out.set("projectiles", trimShots(sync.get("projectiles")));
        }
        Json rooms = Json::array();
        for (const Json& rs : sync.get("roomStates").items()) {
            const int gx = (int)rs.get("gx").asInt(-1), gy = (int)rs.get("gy").asInt(-1);
            Json room = trimRoomState(rs);
            std::string sig = roomSignature(room);
            std::string& last = p.rooms[gx * 64 + gy];
            if (!full && !(gx == p.gx && gy == p.gy) && sig == last) continue;
            last = sig;
            rooms.push(room);
        }
        out.set("roomStates", rooms);
        return true;
    }

private:
    static constexpr int kSlackMs = 10; // senders tick every 16-50 ms; don't slip a whole tick past the interval
    static constexpr int kQuietMs = 1500; // lite peers send their pstate about 10 times a second
    struct Peer {
        int gx = -1, gy = -1;
        int64_t heardAt = -1; // last pstate from this peer
        bool roomNow = false, floorNow = false;
        int64_t pstateAt = -100000, rsyncAt = -100000, wsyncAt = -100000, rosterAt = -100000;
        std::string pstateKey, rsyncKey, floor, roster;
        int64_t sync = -1;
        std::map<int, std::string> rooms;
    };
    // A lite peer that has gone quiet (stalled on a load, or on a bad connection) gets no periodic states until it is
    // heard from again, so they don't queue up and arrive seconds late.
    static bool quiet(const Peer& p, int64_t now) { return p.heardAt >= 0 && now - p.heardAt > kQuietMs; }
    std::map<std::string, Peer> peers_;
};

// ---------------------------------------------------------------- session glue

template <class Players>
std::map<std::string, Caps> capsOf(const Players& players, const std::string& me) {
    std::map<std::string, Caps> out;
    for (const auto& p : players) {
        if (p.peerId != me) out[p.peerId] = p.caps;
    }
    return out;
}

enum class Feed { player, room, world, attack };

// When lite peers are present: full-rate peers get `data` as before (relayFull(id) for indirect ones) and each lite peer
// its own trimmed, paced copy through sendOne(id, message). Returns false without lite peers, so the caller broadcasts
// as before.
template <class Players, class RelayFull, class SendOne>
bool sendSplit(Sender& sender, Feed feed, wiistero::Action& action, const Json& data, const Players& players,
               const std::string& me, const std::set<std::string>& direct, int64_t now, RelayFull relayFull, SendOne sendOne) {
    std::set<std::string> lite;
    for (const auto& p : players) {
        if (p.peerId != me && p.caps.profile.lite) lite.insert(p.peerId);
    }
    if (lite.empty()) return false;
    wiistero::SendOptions full;
    for (const auto& d : direct) {
        if (!lite.count(d)) full.targets.push_back(d);
    }
    if (!full.targets.empty()) action.send(data, full); // empty targets would broadcast to everyone
    for (const auto& p : players) {
        if (p.peerId != me && !direct.count(p.peerId) && !lite.count(p.peerId)) relayFull(p.peerId);
    }
    for (const auto& p : players) {
        if (p.peerId == me || !p.caps.profile.lite) continue;
        Json out;
        const bool due = feed == Feed::player  ? sender.playerState(p.peerId, p.caps.profile, data, now, out)
                         : feed == Feed::room  ? sender.roomSync(p.peerId, p.caps.profile, data, now, out)
                         : feed == Feed::world ? sender.worldSync(p.peerId, p.caps.profile, data, now, out)
                                               : sender.attack(p.peerId, data, now, out);
        if (due) sendOne(p.peerId, out);
    }
    return true;
}

} // namespace Lite
} // namespace Net
