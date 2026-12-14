#include "scenes/scene_manager.hpp"
#include "core/audio.hpp"
#include "gfx/renderer.hpp"
#include "scenes/menu_scenes.hpp"
#include "scenes/virtual_keyboard.hpp"
#include "core/input.hpp"

SceneController g_scenes;

void SceneController::goMenu() { cur_ = SceneId::Menu; MenuScenes::enterMenu(); }
void SceneController::goSkins() { cur_ = SceneId::Skins; MenuScenes::enterSkins(); }
void SceneController::goPets() { cur_ = SceneId::Pets; MenuScenes::enterPets(); }
void SceneController::goJournal() { cur_ = SceneId::Journal; MenuScenes::enterJournal(); }
void SceneController::goSettings() { cur_ = SceneId::Settings; MenuScenes::enterSettings(); }
void SceneController::goLocalLobby() { cur_ = SceneId::LocalLobby; MenuScenes::enterLocalLobby(); }
void SceneController::goOnlineLobby() { cur_ = SceneId::OnlineLobby; MenuScenes::enterOnlineLobby(); }
void SceneController::goGame(const GameStartParams& params) { nextGame_ = params; cur_ = SceneId::Game; GameSceneMod::enterGame(nextGame_); }
void SceneController::goGameOver(const GameOverParams& params) { nextOver_ = params; cur_ = SceneId::GameOver; MenuScenes::enterGameOver(nextOver_); }
void SceneController::goCredits() { cur_ = SceneId::Credits; MenuScenes::enterCredits(); }

void SceneController::updateAndRender(float deltaMs) {
    g_audio.update(deltaMs);

    switch (cur_) {
        case SceneId::Menu:        MenuScenes::updateMenu(deltaMs);        break;
        case SceneId::Skins:       MenuScenes::updateSkins(deltaMs);       break;
        case SceneId::Pets:        MenuScenes::updatePets(deltaMs);        break;
        case SceneId::Journal:     MenuScenes::updateJournal(deltaMs);     break;
        case SceneId::Settings:    MenuScenes::updateSettings(deltaMs);    break;
        case SceneId::LocalLobby:  MenuScenes::updateLocalLobby(deltaMs);  break;
        case SceneId::OnlineLobby: MenuScenes::updateOnlineLobby(deltaMs); break;
        case SceneId::Game:        GameSceneMod::updateGame(deltaMs);      break;
        case SceneId::GameOver:    MenuScenes::updateGameOver(deltaMs);    break;
        case SceneId::Credits:     MenuScenes::updateCredits(deltaMs);     break;
    }

    g_gfx.beginFrame(0x0b0917);
    switch (cur_) {
        case SceneId::Menu:        MenuScenes::renderMenu();        break;
        case SceneId::Skins:       MenuScenes::renderSkins();       break;
        case SceneId::Pets:        MenuScenes::renderPets();        break;
        case SceneId::Journal:     MenuScenes::renderJournal();     break;
        case SceneId::Settings:    MenuScenes::renderSettings();    break;
        case SceneId::LocalLobby:  MenuScenes::renderLocalLobby();  break;
        case SceneId::OnlineLobby: MenuScenes::renderOnlineLobby(); break;
        case SceneId::Game:        GameSceneMod::renderGame();      break;
        case SceneId::GameOver:    MenuScenes::renderGameOver();    break;
        case SceneId::Credits:     MenuScenes::renderCredits();     break;
    }

    // GamePad screen: floor map + inventory in-game, skin picker in the local co-op party menu
    g_gfx.beginGamepadFrame(0x0b0917);
    if (VirtualKeyboard* kb = VirtualKeyboard::current(); kb && g_input.isGamePadConnected()) {
        kb->renderGamepad();
    } else {
        switch (cur_) {
            case SceneId::Game:       GameSceneMod::renderGamepadScreen();     break;
            case SceneId::LocalLobby: MenuScenes::renderLocalLobbyGamepad();   break;
            default:                  MenuScenes::renderGamepadIdle();         break;
        }
    }
    g_gfx.endFrame();
}
