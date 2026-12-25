# Glimmerdeep Wii U

A Nintendo Wii U homebrew port of **Glimmerdeep** (16-bit top-down action roguelike), built with devkitPPC + [WUT](https://github.com/devkitPro/wut) and [Wiistero](https://github.com/faqro/wiistero) for cross-play online co-op with the Phaser/browser version.

Port of [the original game built in Phaser](https://github.com/faqro/glimmerdeep), derived from the [Wii port](https://github.com/faqro/glimmerdeep-wii).

## Building
1. Generate assets (if regenerating `assets_gen/`):
   ```sh
   node tools/extract_phaser_assets.mjs
   node tools/extract_custom_skins.mjs   # optional: re-renders the 8 newer skin sheets (no Electron) into the extracted sprites/manifest
   python tools/pack_wii_assets.py
   ```
   The atlas is still packed in the GX tiled texture layout shared with the Wii port; the renderer untiles it at startup.
2. Configure and build with devkitPPC + WUT (devkitPro `wiiu-dev`, `DEVKITPRO` set, CMake 3.21+):
   ```sh
   cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE=cmake/WiiUToolchain.cmake
   cmake --build build -j
   ```
   Output: `build/glimmerdeep.rpx` and `build/glimmerdeep.wuhb`

## Running
- **Aroma**: copy `glimmerdeep.wuhb` to `sd:/wiiu/apps/` and launch it from the Wii U Menu.
- **Homebrew Launcher**: copy `wiiu/apps/glimmerdeep/{glimmerdeep.rpx,meta.xml}` to the SD card.
- **Cemu**: load `glimmerdeep.rpx` or `glimmerdeep.wuhb`.

Save data, the Wiistero identity key and the network log live in `sd:/glimmerdeep/` (`save.cfg`, `identity.key`, `net.log`, optional `net.cfg` and `cacert.pem`).

## Releases
Publishing a GitHub Release runs [`.github/workflows/release.yml`](.github/workflows/release.yml), which builds `glimmerdeep.rpx`/`glimmerdeep.wuhb` in the pinned `devkitpro/devkitppc` container (WUT is installed with `dkp-pacman`; Wiistero is the pinned pre-built pack, downloaded during configure) and attaches `glimmerdeep-wiiu.zip` (Homebrew Launcher layout: `wiiu/apps/glimmerdeep/{glimmerdeep.rpx,meta.xml}` plus `glimmerdeep/cacert.pem`) and `glimmerdeep-wiiu.wuhb` to the release. The workflow can also be run manually (`workflow_dispatch`) to get the build as an artifact.

**TURN relay for co-op.** To let players behind strict NATs connect, set the repository variable `TURN_CREDENTIALS_URL` (Settings > Secrets and variables > Actions > Variables) to the URL of the Phaser version's turn-credentials Worker (the value used for its `VITE_TURN_CREDENTIALS_URL`). The release workflow bakes only that URL into the build; the game fetches short-lived Cloudflare TURN credentials from it over HTTPS when co-op starts (`src/net/turn_credentials.cpp`) and adds them to the default STUN servers. If the variable is not set, or the Worker cannot be reached, co-op uses STUN only. For a local build, put `#define GD_TURN_CREDENTIALS_URL "https://your-worker.example/"` in `src/net/turn_config.hpp` (git-ignored).
