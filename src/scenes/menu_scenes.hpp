#pragma once
#include "scenes/scene_manager.hpp"

namespace MenuScenes {

void enterMenu();
void updateMenu(float dt);
void renderMenu();

void enterSkins();
void updateSkins(float dt);
void renderSkins();

void enterPets();
void updatePets(float dt);
void renderPets();

void enterJournal();
void updateJournal(float dt);
void renderJournal();

void enterSettings();
void updateSettings(float dt);
void renderSettings();

void enterLocalLobby();
void updateLocalLobby(float dt);
void renderLocalLobby();
void renderLocalLobbyGamepad();

// Fallback GamePad screen for scenes without a dedicated one (title, controls hint)
void renderGamepadIdle();

void enterOnlineLobby();
void updateOnlineLobby(float dt);
void renderOnlineLobby();

void enterGameOver(const GameOverParams& params);
void updateGameOver(float dt);
void renderGameOver();

void enterCredits();
void updateCredits(float dt);
void renderCredits();

} // namespace MenuScenes

namespace GameSceneMod {

void enterGame(const GameStartParams& params);
void updateGame(float dt);
void renderGame();
void renderGamepadScreen();

} // namespace GameSceneMod
