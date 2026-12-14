#include "core/save.hpp"
#include "data/enemies.hpp"
#include "data/items.hpp"
#include "data/palettes.hpp"
#include "data/pets.hpp"
#include "data/weapons.hpp"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <sys/stat.h>

SaveManager g_save;

namespace {

// WUT mounts the SD card at fs:/vol/external01 before main()
constexpr const char* SAVE_DIR = "fs:/vol/external01/glimmerdeep";
constexpr const char* SAVE_PATH = "fs:/vol/external01/glimmerdeep/save.cfg";

bool containsStr(const std::vector<std::string>& v, const std::string& s) {
    return std::find(v.begin(), v.end(), s) != v.end();
}

void pushUnique(std::vector<std::string>& v, const std::string& s) {
    if (!s.empty() && !containsStr(v, s)) v.push_back(s);
}

std::vector<std::string> splitComma(const std::string& s) {
    std::vector<std::string> out;
    size_t i = 0;
    while (i < s.size()) {
        size_t j = s.find(',', i);
        if (j == std::string::npos) j = s.size();
        std::string tok = s.substr(i, j - i);
        if (!tok.empty()) out.push_back(tok);
        i = j + 1;
    }
    return out;
}

std::string joinComma(const std::vector<std::string>& v) {
    std::string out;
    for (size_t i = 0; i < v.size(); ++i) {
        if (i) out += ',';
        out += v[i];
    }
    return out;
}

} // namespace

void SaveManager::init() {
    struct stat sdStat;
    sdMounted_ = (stat("fs:/vol/external01", &sdStat) == 0);
    if (!sdMounted_) return;

    mkdir(SAVE_DIR, 0777);
    FILE* f = std::fopen(SAVE_PATH, "rb");
    if (!f) return;

    std::string content;
    char buf[1024];
    size_t n = 0;
    while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0) content.append(buf, n);
    std::fclose(f);

    size_t pos = 0;
    while (pos < content.size()) {
        size_t eol = content.find('\n', pos);
        if (eol == std::string::npos) eol = content.size();
        std::string line = content.substr(pos, eol - pos);
        pos = eol + 1;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string k = line.substr(0, eq);
        std::string v = line.substr(eq + 1);

        if (k == "name" && !v.empty()) playerName = sanitizeUsername(v.substr(0, 12));
        else if (k == "avatar" && !v.empty()) selectedAvatar = Data::ALL_AVATARS[Data::findAvatarIndex(v)].id;
        else if (k == "pet") selectedPet = (Data::findPet(v) != nullptr) ? v : "none";
        else if (k == "muted") settings_.muted = (v == "1");
        else if (k == "music_vol") settings_.musicVolume = std::max(0, std::min(100, std::atoi(v.c_str())));
        else if (k == "sfx_vol") settings_.sfxVolume = std::max(0, std::min(100, std::atoi(v.c_str())));
        else if (k == "shake") settings_.screenShake = (v != "0");
        else if (k == "particles_reduced") settings_.particlesReduced = (v == "1");
        else if (k == "hints") settings_.showControlHints = (v != "0");
        else if (k == "chat") settings_.chatMessages = (v != "0");
        else if (k == "filter") settings_.filterMessages = (v != "0");
        else if (k == "speedrun") settings_.speedrunCounter = (v == "1");
        else if (k == "hide_names") settings_.hideUsernames = (v == "1");
        else if (k == "hide_env") settings_.hideEnvironmentText = (v == "1");
        else if (k == "backend") settings_.signalingBackend = (v == "mqtt") ? 1 : 0;

        else if (k == "scheme") settings_.preferredScheme = std::max(0, std::min(3, std::atoi(v.c_str())));
        else if (k == "tutorial") settings_.tutorialCompleted = (v == "1");
        else if (k == "nyar_fought") nyarFought = std::max(0, std::atoi(v.c_str()));
        else if (k == "nyar_beaten") nyarBeaten = std::max(0, std::atoi(v.c_str()));
        else if (k == "j_enemies") enemies_ = splitComma(v);
        else if (k == "j_bosses") bosses_ = splitComma(v);
        else if (k == "j_items") items_ = splitComma(v);
    }
}

void SaveManager::save() {
    if (!sdMounted_) return;
    mkdir(SAVE_DIR, 0777);
    FILE* f = std::fopen(SAVE_PATH, "wb");
    if (!f) return;
    std::fprintf(f,
        "name=%s\navatar=%s\npet=%s\n"
        "muted=%d\nmusic_vol=%d\nsfx_vol=%d\nshake=%d\nparticles_reduced=%d\n"
        "hints=%d\nchat=%d\nfilter=%d\nspeedrun=%d\nhide_names=%d\nhide_env=%d\n"
        "backend=%s\nscheme=%d\ntutorial=%d\n"
        "nyar_fought=%d\nnyar_beaten=%d\n"
        "j_enemies=%s\nj_bosses=%s\nj_items=%s\n",
        playerName.c_str(), selectedAvatar.c_str(), selectedPet.c_str(),
        settings_.muted ? 1 : 0, settings_.musicVolume, settings_.sfxVolume,
        settings_.screenShake ? 1 : 0, settings_.particlesReduced ? 1 : 0,
        settings_.showControlHints ? 1 : 0, settings_.chatMessages ? 1 : 0,
        settings_.filterMessages ? 1 : 0, settings_.speedrunCounter ? 1 : 0,
        settings_.hideUsernames ? 1 : 0, settings_.hideEnvironmentText ? 1 : 0,
        settings_.signalingBackend == 1 ? "mqtt" : "nostr",
        settings_.preferredScheme,
        settings_.tutorialCompleted ? 1 : 0,
        nyarFought, nyarBeaten,
        joinComma(enemies_).c_str(), joinComma(bosses_).c_str(), joinComma(items_).c_str()
    );
    std::fclose(f);
}

void SaveManager::discoverEnemy(const std::string& id) {
    if (id == "tutorial_dummy" || containsStr(enemies_, id)) return;
    pushUnique(enemies_, id);
    save();
}

void SaveManager::discoverBoss(const std::string& id) {
    if (containsStr(bosses_, id)) return;
    pushUnique(bosses_, id);
    save();
}

void SaveManager::discoverItem(const std::string& id) {
    if (containsStr(items_, id)) return;
    pushUnique(items_, id);
    save();
}

void SaveManager::unlockAllJournal() {
    for (int i = 0; i < Data::ENEMY_COUNT; ++i) {
        if (std::string(Data::ENEMIES[i].id) != "tutorial_dummy") pushUnique(enemies_, Data::ENEMIES[i].id);
    }
    for (int i = 0; i < Data::BOSS_COUNT; ++i) pushUnique(bosses_, Data::BOSSES[i].id);
    for (int i = 0; i < Data::WEAPON_COUNT; ++i) pushUnique(items_, Data::WEAPONS[i].id);
    for (int i = 0; i < Data::CONSUMABLE_COUNT; ++i) pushUnique(items_, Data::CONSUMABLES[i].id);
    for (int i = 0; i < Data::ARTIFACT_COUNT; ++i) pushUnique(items_, Data::ARTIFACTS[i].id);
    save();
}

bool SaveManager::isEnemyDiscovered(const std::string& id) const { return containsStr(enemies_, id); }
bool SaveManager::isBossDiscovered(const std::string& id) const { return containsStr(bosses_, id); }
bool SaveManager::isItemDiscovered(const std::string& id) const { return containsStr(items_, id); }

std::string sanitizeUsername(const std::string& raw, const std::string& fallback) {
    std::string cleaned;
    bool hasAlnum = false;
    for (char c : raw) {
        unsigned char u = static_cast<unsigned char>(c);
        bool alnum = (u >= 'a' && u <= 'z') || (u >= 'A' && u <= 'Z') || (u >= '0' && u <= '9');
        if (alnum) hasAlnum = true;
        if (alnum || u == ' ' || u == '_' || u == '-') cleaned += c;
    }
    size_t first = cleaned.find_first_not_of(' ');
    size_t last = cleaned.find_last_not_of(' ');
    if (!hasAlnum || first == std::string::npos) return fallback;
    return cleaned.substr(first, last - first + 1);
}

std::string filterProfanity(const std::string& text) {
    static const char* const words[] = {
        "motherfucker", "bullshit", "dumbass", "jackass",
        "faggot", "retard", "nigger", "nigga", "bastard", "asshole",
        "bitch", "pussy", "whore", "cunt", "fuck", "shit", "dick",
        "cock", "slut", "damn", "crap", "piss", "fag"
    };
    static const char* const suffixes[] = { "s", "ed", "ing", "er" };
    std::string out = text;
    std::string lower = text;
    for (char& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));

    auto isWordChar = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; };

    for (const char* w : words) {
        std::string ws(w);
        size_t pos = 0;
        while ((pos = lower.find(ws, pos)) != std::string::npos) {
            bool leftOk = (pos == 0) || !isWordChar(lower[pos - 1]);
            size_t endPos = pos + ws.size();
            size_t matchLen = ws.size();
            for (const char* suf : suffixes) {
                std::string sf(suf);
                if (lower.compare(endPos, sf.size(), sf) == 0) {
                    size_t candEnd = endPos + sf.size();
                    if (candEnd >= lower.size() || !isWordChar(lower[candEnd])) {
                        matchLen += sf.size();
                        endPos = candEnd;
                        break;
                    }
                }
            }
            bool rightOk = (endPos >= lower.size()) || !isWordChar(lower[endPos]);
            if (leftOk && rightOk) {
                for (size_t k = pos; k < pos + matchLen; ++k) out[k] = '*';
            }
            pos += matchLen;
        }
    }
    return out;
}
