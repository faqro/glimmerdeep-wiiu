#pragma once
#include "core/types.hpp"
#include <cstdint>
#include <string>
#include <vector>

enum class SceneId : uint8_t {
    Menu = 0,
    Skins,
    Pets,
    Journal,
    Settings,
    LocalLobby,
    OnlineLobby,
    Game,
    GameOver,
    Credits
};

struct CarriedSkeleton {
    std::string uid;
    std::string staffInstanceId;
    std::string ownerId;
    float hp = 10.0f, maxHp = 10.0f;
    int formationIndex = 0;
};

struct GameStartParams {
    int levelIndex = 0;
    uint32_t floorSeed = 0;
    bool resetRun = true;
    bool isTutorial = false;
    bool tutorialReturnToMenu = false;
    bool exitedTestRoom = false;
    bool restoreReconnect = false;
    bool hasCarryPlayer = false;
    PlayerStateSnapshot carryPlayer;
    std::vector<PlayerStateSnapshot> carryLocalPlayers;
        std::vector<CarriedSkeleton> carrySkeletons;
    uint64_t carryRunStartMs = 0;
    uint32_t carryRunDateNum = 0;
    bool boughtAnything = false;
    bool revivedAnyone = false;
    bool hurtAnyEnemy = false;
    bool healedAtAll = false;
    bool skippedARoom = false;
    bool carryUsedCheats = false;
    int carryRoomsCleared = 0;
};

struct GameOverParams {
    bool victory = false;
    int levelReached = 1;
    int shardsCollected = 0;
    int enemiesDefeated = 0;
};

class SceneController {
public:
    SceneId current() const { return cur_; }

    void goMenu();
    void goSkins();
    void goPets();
    void goJournal();
    void goSettings();
    void goLocalLobby();
    void goOnlineLobby();
    void goGame(const GameStartParams& params);
    void goGameOver(const GameOverParams& params);
    void goCredits();

    void updateAndRender(float deltaMs);

    void setInitialParams(const GameStartParams& p) { nextGame_ = p; }
    bool wantsExit() const { return exitRequested_; }
    void requestExit() { exitRequested_ = true; }

private:
    SceneId cur_ = SceneId::Menu;
    GameStartParams nextGame_;
    GameOverParams nextOver_;
    bool exitRequested_ = false;
};

extern SceneController g_scenes;
