# Kenshi VR implementation and acceptance

The requested deliverable is a functioning native Kenshi VR mod followed by a
single-eye video exercising its features. A simulator scene is not game acceptance.
All rows start **unproven** and require the recorded evidence listed below.

The [2026-09-07 development checkpoint](checkpoint-2026-09-07.md) records current
builds, private evidence and remaining defects. The menu is fixed to the left
forearm with right-controller interaction. Eye-only body filtering preserves
the full native shadow draw, but visible shadow acceptance and body cut edges
remain unresolved.

| Feature | Required in-game evidence | Status |
| --- | --- | --- |
| Launch and compatibility | Hash-checked executable, loaded adapter, reversible VR mode | Unproven |
| Stereo world | Final left/right images during head rotation, lean, walking; geometry, characters, lighting, water, particles and postprocessing present | Unproven |
| Performance | One scene traversal, shared simulation/skinning work, actual CPU/GPU frame timings | Unproven |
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
