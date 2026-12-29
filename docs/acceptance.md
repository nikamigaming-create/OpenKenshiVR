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
records a successful loaded game, wrist and head motion takes, live wrist
inspection, a measured human-male eye-camera correction and bounded native
movement evidence. The prior torso-interior strip is corrected in that fixture.
The atmosphere/fog correction passes the retained scene and sampled head sweep.
Opt-in source-derived hand closure passes sampled head/arm motion and sheath/redraw
on the human-male Iron Club fixture; broader closure remains unaccepted. Quiet timing samples do not
establish sustained 90 Hz. Full native game and physical headset
acceptance remain outstanding.

A simulator session on 2026-12-23 used the vanilla human save and scripted
controllers. It showed pack, trade, wrist dials and Iron Club melee working in the
running game, and warped-shadow box edges gone with cascades. The rows below
keep their earlier status until each one's own evidence is recorded. No
physical headset has been used.

### Journal, navigation and comfort verification

On 2026-12-29 UTC the isolated game ran with a disposable vanilla human
save, ABI 16 and the file-controlled OpenXR simulator. The final pass
sampled both submitted eyes at 1600 × 1664 per eye. Each record joined the
input, native game and image frame. Checks rejected a mismatched frame,
a blank eye and duplicate eyes. These are sparse observations of one body.

| Exercise | Evidence |
| --- | --- |
| Solo journal and map | 60 stereo pairs over 34.718 s. Opened the clock and map, dragged a pin, zoomed, returned to the journal, reopened the map, cleared the pin and folded the map. |
| Arm motion | 73 stereo pairs over 43.922 s. Both arms lifted, turned and lowered under independent head motion. Each bracer appeared in 33 samples with its two supports tied to the solved wrist and elbow. |
| Earlier development runs | Eight characters, selection across legend pages, Hold and a two-person move. A restart restored the large book and 45° snap. Holding the stick produced one turn. Off suppressed turning. Light and full edge shading returned to zero at rest. |

Separate timing runs at 1280 × 720 per eye on a shared RTX 4070 SUPER
missed the 11.1 ms budget for 90 Hz. In a prototype comparison, 83 complete
groups of 64 frames alternated direct vertex and geometry rendering in
the same scene. The direct world path increased median paired cycle time
by 1.33 ms in the world and 0.54 ms on the map. The game keeps geometry
rendering. These measurements describe the comparison build only.
Physical haptics, headset comfort, sustained frame rate, other outfits
and broader combat coverage still require validation.

| Feature | Required in-game evidence | Status |
| --- | --- | --- |
| Launch and compatibility | Hash-checked executable, loaded adapter, reversible VR mode | Partial: paired staging, active-game guard and disposable-save launch observed; complete recovery/VR exit pending |
| Stereo world | Final left/right images during head rotation, lean, walking; geometry, characters, lighting, water, particles and postprocessing present | Partial: fog correction passes matched pose and 119-pair/30.282-second head sweep without prior band; broader scene/weather coverage and continuous motion latency remain unproven |
| Performance | One scene traversal, shared simulation/skinning work, actual CPU/GPU frame timings | Partial: quiet 1000-frame cycle mean 10.955 ms, p95 12.171 ms, p99 17.173 ms, maximum 54.550 ms; sustained 90 Hz and matched optimization attribution unproven |
| Locomotion | Head-relative analog movement, sprint, stop on focus/tracking loss, collision, posture and head-pivot snap turning | Partial: corrected native gain matches open-path displacement; bounded wall refusal/slide, back-away and stop observed; doors, stairs, slopes, loss recovery and broad traversal pending |
| Hands and body | Left/right character-appropriate hands, limb visibility, attached weapons during independent head/hand motion | Partial: human-male arms and opt-in Iron Club closure reviewed in separate sampled head/arm sweeps; broader bodies, clothing, tracking recovery and headset acceptance pending |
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
| Connected body and clothing | Look down, rotate the head and move both hands independently; shoulders, torso, pelvis, clothing and legs stay connected in both eyes, with head/hair excluded | Partial: measured eyelid landmark removes prior interior strip in matched human-male captures; deep-down view retains chest/clothing and sampled head/arm sweeps retain connected limbs; broader bodies and clothing remain unproven |
| Complete shadow | Isolate the player silhouette on daylight ground and move each arm; recognizable native head, torso, clothing and limb shadows remain complete | Unproven |
| Weapon contact and hand closure | Draw, hold, move head/hands independently, sheath, redraw and unequip; one correct item remains attached with convincing grip contact. Open fingers are a failure | Partial experimental pass: default-off source-derived closure retains human-male Iron Club grip through 118-pair head and 100-pair arm sweeps, including reach clamping; sheath opens and redraw regrips. Baseline remains open; unequip, other bodies/weapons and tracking recovery pending. Visual closure does not establish combat readiness |
| Native posture with fixed HMD | Hold the applied XR head pose constant through native standing, stealth/crouch, legitimate prone and standing; measure Head/root height, cached baseline and public posture states before defining camera offsets | Partial: authored-eye build measured standing/stealth/standing at 1.94235/1.12651/1.94289 m with fixed HMD; continuous transition take, prone/crawl and initial-crouch cases pending |
| Physical crouch | Keep native posture unchanged while lowering/restoring the XR head, then repeat during native crouch; camera displacement matches the measured intended policy without recentering or double counting | Partial: simulated 0.4 m lowering/restoration during native sneak preserved the tracking origin with the authored eye; sustained and physical-headset acceptance pending |
| Replacement and appearance changes | Replace body/skeleton with the same character handle, then separately edit proportions while object identities remain unchanged; baseline uses the resulting native body, and held snap deflection waits for neutral | Replacement identity covered by fixture; same-object proportions unresolved; native result unproven |
| Per-hand recovery | Lose each controller during pointer drag, panel grip, shortcut and weapon action; recover with held buttons. Actions cancel without replay, then tracked neutral and a fresh press restore operation | Unproven |
| Wrist reach clamp | Move the left hand through reachable and clamped poses while the head/right pointer move; HUD follows the same-frame solved wrist and clicks hit the visible surface without detachment | Partial: 30.078-second joined take includes 13 left clamp samples; both-eye review and clamped pointer/button transitions required |

Public stealth/prone flags are observations, not a direct actual-stance contract.
The existing 0.3-metre initial head-height floor also needs a legitimate prone
measurement before alteration. Retained geometry, index counts, available pose
fields and successful capture files do not by themselves pass these rows.
