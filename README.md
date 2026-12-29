<img src="assets/icon.svg" width="64" height="64" alt="">

# Shell Co.

A Windows x64 story-mode gang and company plugin targeting Suspect 3.1.0 with VISE 0.9.5. Recruit a persistent crew, assign guards and managers, and operate properties through the in-game phone or keyboard panel.

Open Shell Co. on the phone or press F6. Deposit funds in HQ, then choose **HQ → Browse bases** to buy a hideout at your current location. **Crew → Hire bodyguard** recruits an eligible pedestrian to follow and protect you. Press F8 to hold or resume and F11 to prepare for plugin reload.

[Install and smoke test](INSTALL.md) · [SDK integration map](docs/sdk-map.md) · [Native verification](docs/verify-natives.md)

## Build

Build and run the core with MSVC and no game SDK:

```powershell
cmake -S . -B out/offline -A x64 -DBUILD_TESTS=ON -DBUILD_PLUGIN=OFF
cmake --build out/offline --config Release
ctest --test-dir out/offline -C Release --output-on-failure
```

For the plugin, install the [ViceHook 0.20.0 SDK](https://github.com/0x000NULL/vicehook/releases/tag/v0.20.0) headers and import library, plus `vise.h` and `vise/game_ui.hpp` from the [VISE 0.9.5 Developer SDK](https://github.com/letilav0/vise/releases/tag/v0.9.5). CMake defaults to `third_party/vicehook-0.20.0/SDK` and `third_party/vise-0.9.5-reference/include`. Override them with `-DVICEHOOK_SDK=...` and `-DVISE_INCLUDE=...` when needed.

```powershell
cmake -S . -B out/release -A x64 -DBUILD_TESTS=ON -DBUILD_PLUGIN=ON
cmake --build out/release --config Release
ctest --test-dir out/release -C Release --output-on-failure
cmake --install out/release --config Release --prefix out/package
```

The build uses the static MSVC CRT. Set the display name and package ID in `src/config.h`.
