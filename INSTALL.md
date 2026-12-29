# Install Shell Co.

**Target:** Suspect 3.1.0, Windows x64, story mode. Suspect 3.1.0 bundles **VISE 0.9.5**. Check your runner's VISE version before installing. **Do not add a second `ViceHook.dll` to `mods\` alongside VISE 0.9.0–0.9.8. The game can crash at startup.** The package uses the runner's existing compatibility DLL.

1. Exit the game and runner. Back up the full story-save directory from the active runner profile to a separate folder. Back up `mods\shell-co\` too if upgrading.
2. Check the active runner's `plugins_dir`. Copy the contents of the package's `mods\` there once. The layout below uses `mods\`. For a VISE profile using `plugins\`, substitute that folder throughout. Keep your existing custom catalog when upgrading, merging new entries by ID. Keep the `.pdb` and offline test executable outside the game directory.
3. Check `enable_overlay = true` in the runner's `vise.ini`. Copy the supplied icon to `<scripts_dir>\shell-co\icon.png`. For a custom plugin directory, set `SHELLCO_MODS_DIR` to its absolute path before starting the runner.

```text
<runner>\
  mods\shell-co.asi
  mods\shell-co\properties.json
  scripts\shell-co\icon.png
  mods\shell-co\data\company.json             # created on first successful save
  mods\shell-co\data\company.json.bak         # previous valid save
  mods\shell-co\data\company.lock            # writer lock held while loaded
  mods\shell-co\data\properties_draft.json    # created on coordinate capture
  mods\shell-co\data\shell-co.log
```

| Key | Action |
| --- | --- |
| F6 | Open or close the company panel without the phone |
| F7 | Recruit an eligible aimed-at or nearby street pedestrian |
| F8 | Tell bodyguards to hold position or resume following |
| F9 | Buy a verified property within 30 m, using company funds |
| F10 | Capture player coordinates into `properties_draft.json` |
| F11 | Prepare unload. Saves and releases world objects on the script fiber. |

Use Left and Right for the four views, Up and Down for rows, Enter to select, and Escape or Backspace to go back. Type cash amounts in whole GTA dollars. Crew names entered in-game use basic Latin characters. The same controls work in the phone app and the F6 panel.

## Base of operations

Stand at a clear outdoor entrance and deposit funds from **HQ**. Open **HQ → Browse bases**, choose a hideout, then select **Buy here**. This charges the displayed price and locks the entrance at your position. To preview the marker first, choose **Set entrance here** and then **Buy**. Bases use the existing location and nearby space for staff. Choose room for the guards to stand.

| Hideout | Purchase | Initial guard slots | Daily income before upkeep |
| --- | ---: | ---: | ---: |
| Backstreet Bungalow | $2,500 | 2 | $360 |
| Starter Hideout | $5,000 | 1 | $600 |
| Freight Depot | $15,000 | 4 | $1,800 |
| Palm Estate | $50,000 | 6 | $5,200 |

Your first hideout becomes HQ automatically if you have no base. Choose **Make headquarters** on any other owned property to move the gold safehouse marker. **HQ → Route to HQ** sets GPS. Select the base name in HQ to upgrade it, assign staff, and recall guards.

## Bodyguards

Use **Crew → Hire bodyguard** near a living street pedestrian, or **Crew → [member] → Make bodyguard** for an existing recruit. Both commands resume follow. Four slots are available by default. Change the cap in **Setup**. **Protect me** controls the extra response to nearby attackers while following on foot. Crew also try to board free passenger seats.

Choose **Post at HQ** on a bodyguard to switch them to guard duty. From the HQ property page, use **Call [name]** to bring an active guard back to you. You need a free bodyguard slot. **Hold position** and **Follow me** control the whole escort.

## First business

1. Stand on a clear, walkable outdoor spot with room for staff. Open **Shell Co.** on the phone or press **F6**.
2. In **HQ**, choose **Deposit** and enter `1000` for the cheapest business. The wallet and treasury balances appear on this screen.
3. Select **Sites → For sale → Coin Laundry**. Highlight the business directly when the filter already reads **For sale**. Choose **Set entrance here**. Check the new sale blip, then select **Buy $1,000**. Entrances must be at least 10 m apart. You can move a player-placed entrance until purchase.
4. In **Crew**, recruit a nearby pedestrian. Choose the member to rename, set wages or change duties. In **Sites**, switch to **Owned**, select the business and assign a manager or guard. A working manager boosts income by 15%. Guards respond to nearby street attackers and following crew try free passenger seats.
5. Check **HQ → Transactions** after payday. Active crew, including the bench, draw wages. A shortfall reduces loyalty by 3. Paid days restore 1 loyalty and grant working members 10 XP, with one rank per 100 XP. Downed members recover once their timer expires and the treasury covers the fee. Adjust the fee and delay in **Setup**.

The eight bundled properties start unplaced. Company save format 3 stores your HQ and protection preference and reads formats 1 and 2 automatically. Existing owners can select **Make headquarters** on a property they already own. Player placements take precedence over catalog coordinates for that ID. Back up the company before downgrading. For custom catalogs, F10 writes a separate draft. Copy a draft entry into `properties.json` with a unique ID and reload after F11.

| Catalog field | Meaning |
| --- | --- |
| `id`, `name`, `category` | Stable lowercase ID using letters, digits, hyphens, or underscores. Categories are `hideout`, `warehouse`, `front_business`, `garage`, and `club`. Keep IDs stable once owned. |
| `coords`, `coords_verified` | Verified x, y, z, and heading in degrees. False enables in-game placement. Markers and staff require a verified entrance. |
| `purchase_price`, `base_daily_income`, `base_upkeep` | Nonnegative whole GTA dollars. |
| `max_level`, `guard_slots_base`, `guard_slots_per_level`, `allows_manager` | Level cap from 1 to 10, guard capacity, and manager availability. |
| `available_rackets`, `blip_style` | Racket IDs and either `category` or `hideout` for the map style. |

## In-game smoke test

1. Load a backed-up story save. Check `mods\shell-co\data\shell-co.log` for initialization and confirm the **Shell Co.** tile opens on the phone. Try F6 independently, then check recruitment using F7.
2. Follow the first-property steps. Confirm a single sale marker changes to an owned marker. Check that deposits move equal amounts between balances and an unaffordable withdrawal leaves both balances intact. Press F10 with the panel closed and check the draft separately.
3. Recruit an eligible pedestrian, rename them, and assign them as a guard at the property. Leave the area beyond 160 m from the property, then return within 120 m. Check that the guard returns with the same roster ID and saved assignment. Check that repeated crossings inside the 120–160 m band do not create extra guards.
4. Save, exit, reload the story save, and verify company cash, ownership, upgrades, crew, and settings. Test one payday and a downed or recovered member on the backed-up profile.
5. Press F11 or use **Setup → Prepare unload**. Wait for `Ready to unload` in the mod log. Verify that the phone tile, company markers, and plugin-spawned peds are cleared. Use the runner's reload control, then confirm that markers return once each and the database still loads. VISE 0.9.5 runs its unload callback off the script fiber. Forcing a reload before this step can leave live peds or the phone tile behind until a game restart.

For a startup crash, check for a second `mods\ViceHook.dll` first. Use `ViceHook.log`, `ViceHook-crash.txt` if produced, the runner's `vise.log`, and `mods\shell-co\data\shell-co.log` for diagnosis. If the panel opens but the phone tile is absent, confirm that the icon is under VISE's active scripts directory, the overlay is enabled, and the log has no tile or picture error. Keep a damaged primary and `.bak` for recovery before editing them.
