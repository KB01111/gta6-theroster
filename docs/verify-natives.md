# Native verification

Target: Suspect 3.1.0, VISE 0.9.5, GTA VI Xbox Series 1.0.2.1 image. The adapter was checked against the official release SDK and VISE's pinned source. A local Suspect runtime was not found, so live verification is pending.

| Feature | Implementation and live check |
| --- | --- |
| Recruitment and streaming | `PLAYER::GET_PLAYER_TARGET_ENTITY` and `PED::GET_CLOSEST_PED` use aligned entity output. The code checks human, mission entity, player, live status, distance, and existing handles before adoption. Verify the aimed and nearby paths, an ineligible target, invalidation, and respawn of the exact 64-bit model. |
| Guard and squad tasks | Check CPedGroup follow and hold. Enter a car with two free passenger seats, verify distinct crew seat requests and check exit behavior. Guards sample nearby pedestrians and only engage a living human street NPC within 18 m of the post already fighting the guard or player. Test with bystanders, an attacker, mission NPCs and a defeated attacker. Confirm the guard stops fighting. The dedicated `TASK_GUARD_CURRENT_POSITION` parameters remain unknown. The implemented response uses `TASK_COMBAT_PED` and `TASK_STAND_STILL`. |
| Appearance and weapons | VISE 0.9.5 returns unavailable from `outfitSave` and `outfitApply`. The adapter saves model, maximum health, armor total, and the selected weapon when present. Respawns use the model's default outfit, spread saved armor across verified zones, and try `giveWeapon` with `VISE::_GIVE_ITEM_TO_PED` as fallback. Verify grants and equip behavior on the spawned ped. |
| Wallet | VISE's wallet `moneyGet` and signed `moneyAdd` are verified in the target source. Check debit, credit, insufficient funds, and a near-cap credit in the backed-up save. The adapter checks both balances and reads back the wallet. If a changed wallet cannot be restored after an unexpected result, transfers suspend. The wallet save and mod JSON are separate persistence systems. |
| Map | Check For Sale and owned label colors, map and minimap display, waypoint routing, and clearing markers on unload. VISE provides marker creation and updates through the compatibility layer. |
| Base and escort | Buy two hideouts at different entrances. Switch headquarters and confirm one gold HQ marker and correct GPS. Hire a bodyguard, test hold and follow, post them at HQ, leave streaming range and call them back. Verify the escort rejoins after a vehicle ride and save reload. Toggle Protect me around a hostile pedestrian, then dismiss the bodyguard and check their behavior. |
| Phone | Open phone home after startup. Check for one labeled tile, a `phoneAppShown` log entry and a launch log entry. ViceHook registers the tile, VISE updates its label and supplies the launch event and screen rectangle. Verify HQ, Crew, Sites, Setup, input isolation, toasts, back navigation, closing, and reopening. Test F6 with the icon temporarily unavailable. |
| Clock and unload | Verify a day rollover, a backward time jump, and a capped multi-day jump. With a squad and a property guard active, press F11 to perform script-fiber cleanup and wait for `Ready to unload` before using the runner's unload or reload control. VISE refuses generic native dispatch from the worker-thread unload callback. |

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

Include the launcher version, VISE version, reproduction steps, and the relevant excerpts from `ViceHook.log`, `vise.log`, and `shell-co.log`. The `TODO(verify-native)` log entry refers to clothing persistence.
