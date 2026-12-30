# Native verification

Tested startup on copied profiles with Suspect Native 3.1.0 and 3.1.1, ViceHook 0.37.0 and the Xbox Series 1.0.2.1 image. The optional VISE 0.9.5 build was compiled separately.

On 3.1.1, the mod restored a saved recruit and treasury, registered the phone tile and created eight sale markers. The live test recorded purchases of Freight Depot and Custom Garage, the new depot HQ pin, a manager assignment and a waypoint from the phone. A separate test ledger exercised the menu's $1 withdrawal and deposit against the live wallet. Each settled after one frame, and the final wallet and ledger balances matched their starting values. The test helper is excluded from release packages.

On Suspect Native 3.1.1, the 0.6.0 test equipped an NPC with a Duke 1922 and read back 8 rounds loaded and 100 total. Maximum health rose from 150 to 250. A second NPC occupied a lead Banshee. The model key matched, a separate escort car spawned, and the test confirmed its driver entered, accepted a follow task and left the car. The temporary test helper is excluded from distribution.

The moving convoy test caught a road node facing away from the lead car. After aligning the escort behind the lead car, the lead moved 77.8 m from its starting point and the escort moved 71.8 m. Their final separation was 21.3 m. Both NPCs were released. The final run verified the selected pistol and vest again, though the ammo query returned no entries on that run.

Repeat the checks below for each release.

| Feature | Implementation and live check |
| --- | --- |
| Recruitment and streaming | `PLAYER::GET_PLAYER_TARGET_ENTITY` and `PED::GET_CLOSEST_PED` use aligned entity output. The code checks human, mission entity, player, live status, distance, and existing handles before adoption. Verify the aimed and nearby paths, an ineligible target, invalidation, and respawn of the exact 64-bit model. |
| Guard and squad tasks | Check CPedGroup follow and hold. Enter a car with two free passenger seats, verify distinct crew seat requests and check exit behavior. Guards sample nearby pedestrians and only engage a living human street NPC within 18 m of the post already fighting the guard, player or another crew member at that workplace. Check a manager under attack and a second following escort under attack. Confirm unrelated staff, neutral pedestrians and mission entities are ignored. Test with bystanders, an attacker, mission NPCs and a defeated attacker. Confirm the guard stops fighting. The dedicated `TASK_GUARD_CURRENT_POSITION` parameters remain unknown. The implemented response uses `TASK_COMBAT_PED` and `TASK_STAND_STILL`. |
| Appearance and weapons | Native stores up to 32 item keys from `pedWornKeys` and reapplies one piece per maintenance tick with `pedWornEquip`. Check the look after streaming and save reload. Pieces without keys and body shape may differ. VISE uses the model's default outfit. Check max health, armor and the selected weapon on both paths. |
| Wallet | Check debit, credit, insufficient funds, and a near-cap credit on the copied profile. [ViceHook money transactions](https://github.com/0x000NULL/vicehook/blob/v0.37.0/docs/wiki/cpp-world.md#money) return acceptance before the balance changes. The UI shows the expected balance during settlement and guards against another transfer for up to eight seconds. Withdrawals that would exceed $20,000 are rejected in full. The wallet save and company JSON are separate persistence systems. |
| Map | Check that yellow sale pins show asking prices and the gold HQ is larger on Native. Turn off For sale pins, reload, and confirm only owned locations remain. Route to a hidden sale listing from Sites, then restore all pins and check for duplicates. Verify cleanup on unload. VISE uses stock sizes. |
| Base and escort | Buy two hideouts at different entrances. Switch headquarters and confirm one gold HQ marker and correct GPS. Hire a bodyguard, test hold and follow, post them at HQ, leave streaming range and call them back. Verify the escort rejoins after a vehicle ride and save reload. Toggle Protect me around a hostile pedestrian, then dismiss the bodyguard and check their behavior. |
| Moving convoy | Stop a lead car on a two-way road, assign a Banshee to a following bodyguard and close the menu. Check the escort spawns behind you facing the same way. Drive until the lead moves at least 25 m. Verify the escort moves at least 18 m, finishes within 35 m of the lead and exits after you stop and get out. Recheck with two drivers, a passenger, a blocked road, and Hold. |
| Phone | Open phone home after startup. Check for one tile, a display log entry and a launch log entry. Verify both the tile and F6 stay visible while navigating HQ, Crew, Sites and Setup. Check the three balances, X/G for GPS, the numeric picker, X/Y in text fields, and Back restoring the site selection. Check that the home tile behind the menu stays still, and that input returns to gameplay after closing. |
| Turf patrol | Disable sale pins, start a patrol with an auto recruit and verify the objective pin. Try Hold inside the checkpoint and resume with the escort nearby. Reload on the return leg and complete it. Check the payout, returning escort XP, restored pins and next-payday lockout. |
| Clock and unload | Verify a day rollover, a backward time jump, and a capped multi-day jump. With a squad and a property guard active, press F11 to perform script-fiber cleanup and wait for `Ready to unload` before using the runner's unload or reload control. VISE refuses generic native dispatch from the worker-thread unload callback. |

## Native guard regression

Use an isolated story save outside a mission with a following bodyguard on foot and a Duke 1922 assigned. Keep a neutral pedestrian between the player and an ambient attacker.

1. Enable **Crew → Protect me**. Check that the neutral pedestrian draws no response before combat.
2. Verify the attacker is actually in combat with the player within 18 m. Record the guard's target, selected weapon and group. The guard should engage the attacker with the issued weapon and ignore the bystander.
3. End the attack and move the attacker beyond 18 m. Check that the guard clears the target and rejoins the player's group.
4. Repeat with **Protect me** off. Shell Co. should never assign a target to the escort. The game's own group AI can still respond.
5. At a staffed property, repeat with an attacker targeting a coworker. Check the guard walks back to the post after leaving combat.

## Trace captures

Run these in the ViceHook console if the active console exposes tracing. If the bundled VISE console lacks those commands, capture its logs and leave the affected adapter behavior gated. Do not install a second hook to get a console.

| Capture | Command | Exercise |
| --- | --- | --- |
| Targeting | `trace PLAYER::*` | Aim at a civilian, then a scripted character. |
| Appearance and guard candidates | `trace count 10` | Use a known working outfit or guard command and capture the native names and argument cells. |
| Entity ownership | `trace ENTITY::*` | Recruit, leave a property, and unload the plugin. |
| Task and vehicle behavior | `trace TASK::*` | Toggle follow, hold outside a property, then get in and out of a vehicle. |
| Weapon restore | `trace WEAPON::*` | Return to a streamed-out recruit with a stored weapon. |
| Map and waypoint | `trace count 10` | Set a waypoint, then unload with a company map marker present. |
| Time | `trace CLOCK::*` | Advance game time across midnight and observe the six calendar reads. |

Include the launcher and hook versions, reproduction steps and relevant excerpts from `ViceHook.log`, `shell-co.log` and, on VISE, `vise.log`.
