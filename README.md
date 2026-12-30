<img src="assets/icon.svg" width="64" height="64" alt="">

# Shell Co.

On Native, **Sites → Walk-in properties** includes a blue **Entry observed** pin before your first visit. A test pedestrian walked through this doorway in both directions on Suspect Native 3.2.0. Follow GPS to the street side, walk inside and choose a hideout or business. Listing or buying the room replaces the entrance pin.

On Native, Shell Co. watches nearby pedestrians crossing doorways while you explore on foot. Blue **Entry observed** pins remember a crossing by you or a pedestrian. To keep these and hide unconfirmed routes, leave **Walk-in pins** on and disable **Route suggestions** in Setup.

On Suspect Native, hold **LT** while facing a pedestrian within 5 m. Press **D-pad Right** on the Shell Co. prompt beside the regular interaction menu. Pick bodyguard or auto duty, then issue weapons and armor. The same shortcut on a crew member opens their gear directly.

If the game gives you no target, stand on foot within 2.5 m and face one person directly. In a crowd, move closer or use the game's own targeting to pick someone.

**Possible walk-in** suggestions appear only under **Sites → Walk-in properties**. Pick one to set GPS. Some routes end outdoors or behind locked doors. Enter a building and stay inside for two seconds to remember its entrance. To hide ordinary listings, turn **Setup → For sale pins** off and leave **Walk-in pins** on.

A Windows x64 story-mode gang and company plugin for Suspect Native 3.1.0 and 3.1.1 with ViceHook 0.37.0. A separate build supports VISE 0.9.5. Recruit a persistent crew, assign guards and managers, and operate eight fixed properties plus up to twelve walk-ins through the phone or F6.

Walk into an accessible building off mission and open **Sites → Walk-in properties**. When **Interior detected** appears, buy a hideout or business, or list it for free and buy later from **For sale**. On return, open the same menu to manage the property. Choose **Work a shift** once per payday for $150 per level and 20 XP for active staff. Ownership uses the existing interior and does not unlock doors.

Open **Choose a first property** and highlight a site. Press **X** on the controller or **G** on the keyboard to set GPS. Check its daily net and price before funding the purchase. Choose **Assign guard** or **Assign manager** to hire someone nearby or transfer an existing member. Use the D-pad and A/B or arrows, Enter and Escape. F8 toggles escort duties and F11 prepares for reload.

To give up a property, choose **Sell property** and review the offer. Confirming returns half the purchase and upgrade costs to your treasury. Your crew stays hired. You can buy the site again or remove a sold walk-in from **For sale**.

Under **Crew → [member] → Gear & vehicle**, assign a service pistol, copy your equipped weapon, issue armor or pick a personal escort car. Stop on a clear road with bodyguards following to assemble the convoy.

With **Crew → Protect me** on, escorts on foot watch for attackers within 18 m. Native checks nearby pedestrians together so someone standing closer won't hide a threat. Turning it off disables Shell Co.'s orders. The game's own group AI may still fight back. Property guards defend their post independently and walk back after combat.

## Gang & turf

Open **Gang & turf** on the overview to name your gang and start a patrol from an owned property. Follow the GPS to your property, visit the marked checkpoint, then return. You only need to own the starting site. Each stop needs you within 30 m and a following bodyguard within 45 m of you. Auto duty can temporarily supply an escort. Use the patrol screen to restore GPS, resume following or cancel. Progress saves at each stop.

- Each site can pay once per payday. Earn $300 for the gang and 1 respect. Returning escorts earn 25 XP and 5 loyalty. Every 3 respect adds $100 per patrol and 10 starting XP for new hires, up to $800 and 50 XP.
- Each completed run adds one turf level at that property, worth 5 percentage points of income per level up to 15. After the first payday, keep an active guard on site or patrol again to hold it. Missed payroll always costs one level.
- Patrols rotate among verified sites at least 100 m from the start. The checkpoint appears even with sale pins hidden.

## Auto duty and recruitment

Target a street pedestrian or let the crew pick the nearest eligible person found within 18 m. People fighting you are ineligible. **Crew → Hire for auto duty** previews the likely job and estimated change in daily net, including the $100 wage. An armed recruit may trade places with another volunteer. **Hire bodyguard** and hiring directly from a property give fixed orders.

Choose **Enable auto duty** on an existing member to let them switch jobs. Volunteers cover managers at income-producing sites first, then one guard per site, then bodyguard openings, then extra guard posts. Managers prioritize higher-income sites. Guards prioritize established turf, then income. Spare volunteers wait on the bench and still draw pay. Downed volunteers free their posts until they recover. **Lock current duty** or any manual assignment stops automatic transfers for that member. Existing saves start with fixed orders.

Paid shifts earn 10 XP. Every 100 XP earns a rank up to rank 100. Active managers boost income by 15%, plus one percentage point per rank above the first, up to 25%. At a site running a racket, active guards add 5 points each plus one per extra rank, capped at 10 points combined. Check activity for promotions and job changes.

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
