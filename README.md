<img src="assets/icon.svg" width="64" height="64" alt="">

# Shell Co.

A Windows x64 story-mode gang and company plugin for Suspect Native 3.1.0 and 3.1.1 with ViceHook 0.37.0. A separate build supports VISE 0.9.5. Recruit a persistent crew, assign guards and managers, and operate eight properties through the phone or F6.

Open **Choose a first property** and highlight a site. Press **X** on the controller or **G** on the keyboard to set GPS. Check its daily net and price before funding the purchase. Choose **Assign guard** or **Assign manager** to hire someone nearby or transfer an existing member. Use the D-pad and A/B or arrows, Enter and Escape. F8 toggles escort duties and F11 prepares for reload.

Under **Crew → [member] → Gear & vehicle**, assign a service pistol, copy your equipped weapon, issue armor or pick a personal escort car. Stop on a clear road with bodyguards following to assemble the convoy.

[Install and smoke test](INSTALL.md) · [SDK integration map](docs/sdk-map.md) · [Native verification](docs/verify-natives.md)

## Build

Build and run the core with MSVC and no game SDK:

```powershell
cmake -S . -B out/offline -A x64 -DBUILD_TESTS=ON -DBUILD_PLUGIN=OFF
cmake --build out/offline --config Release
ctest --test-dir out/offline -C Release --output-on-failure
```

For Native, unpack [ViceHook 0.37.0](https://github.com/0x000NULL/vicehook/releases/tag/v0.37.0) under `third_party/vicehook-0.37.0` or pass `-DVICEHOOK_SDK=.../SDK`. The plugin package expects the matching runtime in the Native mods directory.

For VISE use a separate build and install directory with `-DSHELLCO_VISE=ON`, `-DVICEHOOK_SDK=.../SDK` from [ViceHook 0.20.0](https://github.com/0x000NULL/vicehook/releases/tag/v0.20.0) and `-DVISE_INCLUDE=.../include` from the [VISE 0.9.5 Developer SDK](https://github.com/letilav0/vise/releases/tag/v0.9.5). Keep standalone ViceHook out of VISE profiles.

```powershell
cmake -S . -B out/release -A x64 -DBUILD_TESTS=ON -DBUILD_PLUGIN=ON
cmake --build out/release --config Release
ctest --test-dir out/release -C Release --output-on-failure
cmake --install out/release --config Release --prefix out/package
```

The Native test build also runs the phone frame loop against simulated ViceHook calls. It checks controller editing, panel caching, launch and back-button handling, input capture and cleanup. The test executable runs without loading a game or the ViceHook DLL.

The build uses the static MSVC CRT. Set the display name and package ID in `src/config.h`.
