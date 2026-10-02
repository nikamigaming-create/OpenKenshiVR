# Kenshi VR implementation and acceptance

The requested deliverable is a functioning native Kenshi VR mod followed by a
single-eye video exercising its features. A simulator scene is not game acceptance.
All rows start **unproven** and require the recorded evidence listed below.

The [2026-09-07 development checkpoint](checkpoint-2026-09-07.md) records current
builds, private evidence and remaining defects. The menu is fixed to the left
forearm with right-controller interaction. Eye-only body filtering preserves
the full native shadow draw, but visible shadow acceptance and body cut edges
remain unresolved.

The [2026-10-01 reliability polish](polish-2026-10-01.md) adds connected body
selection, snap/menu/combat recovery, scaled weapon contact and capture
regressions plus a fresh synthetic simulator run. Both modules build and their
fixtures pass. The [2026-10-02 native checkpoint](native-verification-2026-10-02.md)
records a successful loaded game, both-eye captures, a 30-second wrist motion
take and live wrist inspection. Camera/body visibility, hand closure and the
90 Hz performance target currently fail. Full native game and physical headset
acceptance remain outstanding.

| Feature | Required in-game evidence | Status |
| --- | --- | --- |
| Launch and compatibility | Hash-checked executable, loaded adapter, reversible VR mode | Unproven |
| Stereo world | Final left/right images during head rotation, lean, walking; geometry, characters, lighting, water, particles and postprocessing present | Unproven |
| Performance | One scene traversal, shared simulation/skinning work, actual CPU/GPU frame timings | Failed: retained 1280-by-720 sample approximately 42 Hz; native optimization comparison pending |
| Locomotion | Head-relative analog movement, sprint, stop on focus/tracking loss, collision, posture and head-pivot snap turning | Unproven |
| Hands and body | Left/right character-appropriate hands, limb visibility, attached weapons during independent head/hand motion | Unproven |
| Equipped items | Resolve each equipped game item dynamically; retain its mesh/material and respond to inventory changes | Unproven |
| All melee weapon families | Katana, sabre, hacker, heavy, polearm, blunt and martial arts; swing contact, target response, game damage rules and cooldown | Unproven |
| Ranged weapons | Every installed personal ranged item uses its actual firing/ammunition/reload rules; test representative crossbows and modded variants | Unproven |
| Turrets | Valid interaction, aim, ammo/readiness, firing and exit | Unproven |
| World interactions | Pickup, characters, downed characters, buildings and contextual actions | Unproven |
| GUI pointer | Readable live game GUI, left/right clicks, dragging outside initial bounds, scroll, focus cancellation and window recovery | Partial: right-controller click on left forearm inventory button exercised; earlier grip movement and moved-window close exercised with simulated controllers; full coverage unproven |
| Blocking menus | Main menu, loading, character creation, inventory, equipment, stats, map, squads, research, crafting/building, trading, loot, dialogue, save/load, settings and exit remain reachable | Unproven |
| Dialogue | Valid target/range, readable responses, selection, close/reopen, combat suppression while focused | Unproven |
| Haptics | Valid controller action, bounded pulse on accepted interaction, graceful inactive runtime | Unproven |
| Recovery | Tracking loss, session loss, resize, game load, character change and VR exit restore valid state | Unproven |

Weapon coverage is based on the equipped item and installed data, not a hand-picked
list of model filenames. Unsupported states must be explicit. Modded weapons may
need grip calibration and their own acceptance samples.

For each visual row, retain both submitted eyes and frame/pose/input telemetry.
Observe at least 30 wall-clock seconds per motion case, including transitions.
The requested viewing artifact is a single-eye edit; it cannot alone prove stereo.
Negative cases include missing tracking, stale frame data, lost GUI focus during
dragging, unavailable geometry and an unloaded equipped item. Physical comfort and
controller alignment remain unproven until exercised in a headset.

## Next native rig and recovery cases

Use the current paired modules, a disposable native save and `-RigBoneInventory`.
Retain process/build identity, both submitted eyes, joined image/input/game frame
IDs, applied XR poses and native rig telemetry. Each motion case needs at least
30 wall-clock seconds. The current recorder moves the head with controllers
neutral; moving-hand and button-transition cases need additional semantic input
and their own recorded evidence.

| Case | Native test and acceptance condition | Status |
| --- | --- | --- |
| Connected body and clothing | Look down, rotate the head and move both hands independently; shoulders, torso, pelvis, clothing and legs stay connected in both eyes, with head/hair excluded | Failed: torso/clothing interior crosses the camera; full native head-vector correction awaiting game verification |
| Complete shadow | Isolate the player silhouette on daylight ground and move each arm; recognizable native head, torso, clothing and limb shadows remain complete | Unproven |
| Weapon contact and hand closure | Draw, hold, move head/hands independently, sheath, redraw and unequip; one correct item remains attached with convincing grip contact. Open fingers are a failure | Failed: drawn Iron Club attached with open fingers; stock skeletons lack articulated finger chains; authored mesh closure unknown |
| Native posture with fixed HMD | Hold the applied XR head pose constant through native standing, stealth/crouch, legitimate prone and standing; measure Head/root height, cached baseline and public posture states before defining camera offsets | Unproven; posture camera contract unresolved |
| Physical crouch | Keep native posture unchanged while lowering/restoring the XR head, then repeat during native crouch; camera displacement matches the measured intended policy without recentering or double counting | Unproven |
| Replacement and appearance changes | Replace body/skeleton with the same character handle, then separately edit proportions while object identities remain unchanged; baseline uses the resulting native body, and held snap deflection waits for neutral | Replacement identity covered by fixture; same-object proportions unresolved; native result unproven |
| Per-hand recovery | Lose each controller during pointer drag, panel grip, shortcut and weapon action; recover with held buttons. Actions cancel without replay, then tracked neutral and a fresh press restore operation | Unproven |
| Wrist reach clamp | Move the left hand through reachable and clamped poses while the head/right pointer move; HUD follows the same-frame solved wrist and clicks hit the visible surface without detachment | Partial: 30.078-second joined take includes 13 left clamp samples; both-eye review and clamped pointer/button transitions required |

Public stealth/prone flags are observations, not a direct actual-stance contract.
The existing 0.3-metre initial head-height floor also needs a legitimate prone
measurement before alteration. Retained geometry, index counts, available pose
fields and successful capture files do not by themselves pass these rows.
