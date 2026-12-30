# Install Shell Co.

**Choose your runner before installing.** Suspect Native 3.1.0 and 3.1.1 use standalone ViceHook 0.37.0. The optional VISE 0.9.5 build uses the runner's compatibility DLL. **Never add standalone ViceHook to a VISE profile.** If the launchers share a mods folder, separate their mods before switching.

1. Exit the game and runner. Back up the full story-save directory from the active runner profile to a separate folder. Back up `mods\shell-co\` too if upgrading.
2. Check the active runner's `plugins_dir`. Copy the contents of the package's `mods\` there once. The layout below uses `mods\`. For a VISE profile using `plugins\`, substitute that folder throughout. Keep your existing custom catalog when upgrading, merging new entries by ID. Keep the `.pdb` and offline test executable outside the game directory.
3. **Native** uses `%LOCALAPPDATA%\Suspect\mods` by default. The Native bundle includes `mods\ViceHook.dll`. For plugin-only builds, put one `bin\ViceHook.dll` from [the 0.37.0 release](https://github.com/0x000NULL/vicehook/releases/tag/v0.37.0) next to the ASI. Keep only one copy. The generic phone tile shows the company name when highlighted. Selecting it opens the same panel as F6. ViceHook uses a separate window by default. Optional in-frame drawing falls back to this window on unsupported HDR formats. Keep the game in front.
4. **VISE only** needs `enable_overlay = true` in `vise.ini` and the supplied icon in `<scripts_dir>\shell-co\icon.png`. For a custom plugin directory on either host, set `SHELLCO_MODS_DIR` to its absolute path.

```text
<runner>\
  mods\shell-co.asi
  mods\shell-co\properties.json
  scripts\shell-co\icon.png                 # VISE only
  mods\shell-co\data\company.json             # created on first successful save
  mods\shell-co\data\company.json.bak         # previous valid save
  mods\shell-co\data\company.lock            # writer lock held while loaded
  mods\shell-co\data\properties_draft.json    # created on coordinate capture
  mods\shell-co\data\shell-co.log
```

| Key | Action |
| --- | --- |
| F6 | Open or close the company panel without the phone |
| G or controller X | Set GPS for the highlighted site, base or posted crew member |
| F7 | Recruit an eligible aimed-at or nearby street pedestrian |
| F8 | Tell bodyguards to hold position or resume following |
| F9 | Buy a verified property within 30 m, using company funds |
| F10 | Capture player coordinates into `properties_draft.json` |
| F11 | Prepare unload. Saves and releases world objects on the script fiber. |

Use Left and Right for tabs, Up and Down for rows, Enter to select, and Escape or Backspace to go back. On an Xbox-compatible controller use the D-pad, A to select and B to go back. In an edit field, type on the keyboard or cycle characters with the D-pad, append with A, erase with X, save with Y and cancel with B. Amounts are whole GTA dollars.

The phone and F6 show the same three figures while you browse or enter an amount. **Treasury** is company cash, **Wallet** is the current character's cash and **Daily net** is projected income after upkeep and payroll.

**HQ → Deposit** takes the amount you enter from the current character's wallet. **Withdraw** shows how much fits under the $20,000 wallet limit. An oversized withdrawal leaves both balances alone. After a successful transfer, wait for the game to update the wallet before transferring again. Check **Transactions** for the exact amount and resulting balance.

## Base of operations

Press **X** or **G** on a highlighted address to set GPS without opening a submenu. In an edit field, X still erases and G types a letter. Back from a property returns to that site in the list.

Yellow pins show asking prices. A gold safehouse marks HQ. Other owned properties use blue for hideouts, green for businesses, orange for warehouses, purple for garages and pink for clubs. Red flags overdue payroll. HQ stays gold and shows the warning in its label. Native enlarges HQ and reduces the size of sale pins. **Setup → For sale pins** hides unsold sites without removing owned pins or changing the market list.

Site figures show daily income minus upkeep, before company payroll. On an owned property, check the daily change beside each racket. If the wallet covers an upgrade shortfall, **Deposit** transfers exactly that amount. Select **Upgrade** separately to confirm the purchase.

Open **Choose a first property** or **Sites** to see buildings sorted by price. **Browse bases** lists hideouts and owned businesses. All eight sites have fixed map pins. Use **Set waypoint** to visit. **Can fund** means the wallet covers the shortfall. Select **Deposit** to transfer that exact amount. For a larger purchase, **Deposit amount** lets you fund it in stages from the same page. Once the company can pay, the site shows **Ready**. Select **Buy** to complete the purchase. The eight fixed pins mark operating locations. Some have no accessible interior.

**Sites → Walk-in properties** lets you buy up to 12 additional locations. Enter an accessible building on foot outside missions and look for **Interior detected**. Pick a spot near the door that you can return to. Choose **Buy hideout** ($1,500, $200/day before wages) or **Buy business** ($3,000, $500/day before wages). Deposit any shortfall first. Your saved pin marks where you stood. Keep walk-ins at least 25 m apart. The game controls door access, so avoid temporary locations.

To scout without spending, select **List hideout** or **List business** instead. The location appears under **For sale** with a GPS destination. Open its listing to buy later or choose **Remove listing** to free the slot. The twelve slots include saved listings and purchases.

Return inside within 12 m of a saved pin and open **Walk-in properties**. The first row opens the property directly. For any owned site you can also use **Sites → Owned → [property] → Work a shift** within 12 m. Walk-ins require you to be inside. Each shift adds $150 per level to the treasury and gives active staff there 20 XP. Each property gets one shift per payday.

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

### Crew gear and convoy

Open **Crew → [member] → Gear & vehicle** from the phone or F6. Use the D-pad and A to choose gear. B returns to that member. Assignments are free and saved per person. Members on the bench or away from your location receive their gear when they next appear.

Use **Sell property** from the property page, even from a distance. **Keep property** cancels. **Confirm sale** credits half the purchase and upgrade costs to your treasury and resets upgrades, turf and rackets. Manual staff move to the bench and automatic staff take new assignments. Selling your HQ clears its designation. Finish or cancel patrols involving the property first. Sold walk-ins remain listed until you remove them.

**Walk-in pins** is on by default. Walk outdoors off mission and allow about 20 seconds for the nearby scan. **Sites → Walk-in properties** lists up to 16 **Possible walk-in** suggestions. Select one to set GPS. These unconfirmed routes never create minimap pins and may end outside a building or behind a locked door.

Enter a building on foot and stay inside for two seconds to remember the doorway. The map remembers up to 32 visited entrances. Listing or buying a nearby walk-in replaces its discovery pin. **Setup → Walk-in pins** controls scanning, visited pins and unowned walk-in listings separately from **For sale pins**.

On Suspect Native, hold **LT** within 5 m of a person until the interaction prompt appears. Use **D-pad Right** for recruitment or crew equipment. Release LT and choose with A. A new recruit goes directly to gear selection. If your target leaves, focus again. Story characters and combatants are excluded.

When the game has no target, Shell Co. checks for one visible person on foot directly ahead within 2.5 m. Face them on foot and keep a clear line of sight. If two people overlap, use the game's targeting or step to one side.

On Native, blue **Entry observed** markers also appear when a nearby pedestrian walks from outdoors into the same interior for two consecutive samples. The pin marks their last outdoor position. Turn off **Setup → Route suggestions** to hide unconfirmed routes from the list. NPC access does not guarantee player access or continuing availability during missions.

Native remembers recruit outfits for repeat spawns during a session. After a restart, it restores up to 32 saved pieces while the panel is closed. It checks the worn items, retries missing pieces once, and only caches a restored outfit after finding every saved item. The game may still reject incompatible pieces.

Versions 0.7.x and 0.8.x upgrade company saves to schema 7. Back up company data first. Restore the matching backup if you downgrade.

- **Duke 1922** assigns a service pistol. **Copy my weapon** uses your equipped weapon type. Draw it before opening F6. Close the panel to let the game load it. **Original weapon** restores the recruitment selection.
- **Armor vest** adds 100 to maximum health on deployment. It does not refill continuously.
- **Banshee** assigns a separate escort car. For **Copy my car**, sit in the driver seat and open F6. Only the model is copied. Your own car stays yours.
- Choose **Make bodyguard** for posted staff and turn on **Follow me**. Close the panel, stop on a clear road and leave space for the convoy. Drivers deploy when you are in a vehicle. They return to foot escort when you get out. **Ride with me** restores passenger behavior.

The game manages traffic and pathfinding. Keep a little space around the lead car. Gear and car assignments survive a restart. Spawned cars, their occupants and their current positions are temporary.

## First business

1. Open **Shell Co.** from the phone or F6.
2. Select **Choose a first property → Coin Laundry**. If your treasury is empty, choose **Deposit $1,000**. You can also transfer funds manually in HQ.
3. Select **Buy $1,000**. Choose **Make headquarters** if you want to run the gang from this business.
4. Choose **Assign manager** or **Assign guard**. Select a member to transfer them, or recruit directly from nearby pedestrians. A working manager boosts income by 15%. Rename members and change their pay or duties in Crew.
5. Check **HQ → Transactions** after payday. Active crew, including the bench, draw wages. A shortfall reduces loyalty by 3. Paid days restore 1 loyalty and grant working members 10 XP, with one rank per 100 XP. Downed members recover once their timer expires and the treasury covers the fee. Adjust the fee and delay in **Setup**.

Company format 4 reads versions 1–3 and adds clothing keys for new Native recruits. Existing placed sites keep their positions. Back up the company before downgrading. For custom catalogs, F10 writes a separate draft. Copy a draft entry into `properties.json` with a unique ID and reload after F11. Set `coords_verified` to false for optional manual placement. Custom entrances must be at least 10 m apart.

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

On Native, loader error 126 can indicate a missing ViceHook DLL. Look for one loaded ASI in `ViceHook.log` and eight pin creation messages in `mods\shell-co\data\shell-co.log` once story mode starts. On VISE, check for a second hook, check `vise.log` and confirm the icon is under the active scripts directory. Keep a damaged primary and `.bak` for recovery before editing them.
