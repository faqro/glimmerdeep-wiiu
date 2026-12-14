#pragma once
#include "core/types.hpp"
#include <string>
#include <vector>

struct GameSettings {
    bool muted = false;
    int musicVolume = 100; // 0..100
    int sfxVolume = 100;   // 0..100
    bool screenShake = true;
    bool particlesReduced = false;
    bool showControlHints = true;
    bool chatMessages = true;
    bool filterMessages = true;
    bool speedrunCounter = false;
    bool hideUsernames = false;
    bool hideEnvironmentText = false;
    int signalingBackend = 0; // 0 = nostr, 1 = mqtt
    int preferredScheme = 0;  // 0 = auto, 1 = pro/classic controller, 2 = gamecube, 3 = gamepad
    bool tutorialCompleted = false;
};

class SaveManager {
public:
    void init();
    void save();

    GameSettings& settings() { return settings_; }
    const GameSettings& settings() const { return settings_; }

    std::string playerName = "Wanderer";
    std::string selectedAvatar = "lavender";
    std::string selectedPet = "none";

    int nyarFought = 0;
    int nyarBeaten = 0;

    void discoverEnemy(const std::string& id);
    void discoverBoss(const std::string& id);
    void discoverItem(const std::string& id);
    void unlockAllJournal();

    const std::vector<std::string>& discoveredEnemies() const { return enemies_; }
    const std::vector<std::string>& discoveredBosses() const { return bosses_; }
    const std::vector<std::string>& discoveredItems() const { return items_; }

    bool isEnemyDiscovered(const std::string& id) const;
    bool isBossDiscovered(const std::string& id) const;
    bool isItemDiscovered(const std::string& id) const;

    bool sdAvailable() const { return sdMounted_; }

private:
    GameSettings settings_;
    std::vector<std::string> enemies_;
    std::vector<std::string> bosses_;
    std::vector<std::string> items_;
    bool sdMounted_ = false;
};

std::string filterProfanity(const std::string& text);

// Player-typed usernames only: keeps ASCII letters, digits, spaces, underscores and dashes, clips leading/trailing
// spaces, and falls back when no letter or digit remains.
std::string sanitizeUsername(const std::string& raw, const std::string& fallback = "Wanderer");

extern SaveManager g_save;
