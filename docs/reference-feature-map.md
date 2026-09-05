# Reference feature map

This is a static inventory of the two user-supplied binaries, not a claim that every feature works in-game. No reference DLL was executed for this analysis. No decompiled implementation is included in this project.

## Baseline

| File | Architecture | SHA-256 |
| --- | --- | --- |
| KenshiVR.dll | PE32+ AMD64 | dd8a5825434edb3874633bfa0042c7d1a9af86794fac4dff373bf28bba4d6148 |
| KenshiVR_XrHost.dll | PE32+ AMD64 | c9bffc3c20471935b5d7d3b38f84af221989afb92281c09d2c9b549a1633ac54 |

The supplied RE_Kenshi.json registers KenshiVR.dll. The .mod file is 46 bytes; the package contains no additional models, textures, scripts, build files or source code. Model/material lookup in the plugin points toward use of assets available in the game installation.

Addresses below are RVAs, relative to each module's image base. `probable` means supported by strings plus code references or API calls. `tentative` means a string or configuration label without enough control-flow evidence. No reference gameplay behavior is marked runtime-confirmed.

## Observed behavior and independent implementation contracts

| Area | Evidence and confidence | Contract for our implementation |
| --- | --- | --- |
| Startup and mode selection | **Probable.** Plugin entry 0xb5c0; hook-success reference 0xb813; mode-selection reference 0x74b4. Labels cover off, theater, tracked and stereo; F10 cycles modes. | Explicit modes with reversible transitions; restore the desktop camera, HUD and cursor when exiting VR. |
| Game integration | **Probable.** Imports and startup logs identify KingOfRenderThread::mainloop, CharMovement::_NV_update, CameraClass::update and KenshiLib::AddHook. | A version-checked game adapter owns game updates, movement and camera handoff. Keep game state changes separate from stereo rendering. |
| Runtime and image transport | **Probable.** D3D11, OpenXR LOCAL/VIEW spaces, quad and eye swapchains. Eye creation reference: host 0x1d3c. Host submit entry: 0x4800. | Use a single acquired two-layer XR image for our stereo path. Render both views from the same predicted display time. A separate quad surface may display menus. |
| Host bridge | **Probable.** Seven exported host functions listed below. SubmitEye validates a 0/1 index and stores it under a lock; it does not take a texture pointer in the inspected entry. Update copies a 0x134-byte snapshot into a caller buffer. | Design our own versioned bridge. Publish pose/input/frame data atomically; reject incompatible versions. Do not assume the reference's unspecified field layout. |
| Locomotion | **Probable.** Direct movement IAT call 0x6637; stop reference 0x670e; sprint reference 0xafe7. | Map analog input to movement once per game update, apply a dead zone, and stop on lost input/focus. Declare the movement reference frame. Sprint is a state, not a repeated command. |
| Height, posture and limbs | **Probable.** Limb-state reference 0x8555; tracking diagnostics 0xb20c. Logs identify skeleton/pelvis height, missing arms/legs, prone get-up orders and a fallback get-up flag. | Derive player height from valid character state; preserve crouch/prone differences. Missing limbs affect presentation. Moving while prone must use the game's accepted recovery path. |
| Camera control and calibration | **Probable.** Camera-lock reference 0x732c; parent-inverse mapping and non-finite/resync traces. Serialized eye height, world scale, near clip, pitch/roll flips, eye swap and IPD scale. | Keep local, parent and world coordinates explicit. Reject non-finite transforms; re-anchor after a game camera discontinuity. Correct stereo projections must not depend on diagnostic axis flips. |
| Hands and body | **Probable.** Hand creation reference 0x57ca; tracking-loss reference 0x8ade. Labels identify hiding/restoring the first-person body. | Use one hand representation per side. Bind it to tracked grip pose, handle tracking loss deliberately, and restore body visibility on mode exit. A full articulated arm/IK system is not established by the current evidence. |
| Hand model/material recovery | **Probable** for resource searches and fallback branches; asset quality unverified. Logs identify hand/glove/prosthetic searches, ranked candidates, explicit mesh/material overrides, flesh-texture selection and placeholder markers. | Resolve assets from the user's installed game; validate geometry and materials before showing them. Fall back deterministically when data is absent. Do not substitute an unrelated mesh silently. |
| Equipped weapons | **Probable.** Resource/donor/material traces at strings 0x14fb0–0x150f8 and related Ogre imports. Weapon meshes are selected by equipped item, with delayed retries while geometry loads and borrowed material/custom parameters. | Bind held visuals to the actual equipped item. Keep loading asynchronous, cache resolved assets, and preserve material bindings. Use an explicit grip transform per weapon family. |
| Melee and unarmed attacks | **Probable.** Damage construction at 0xadad, virtual target call 0xadd2 and strike trace 0xae70. Strings distinguish fist/blade, swing direction/speed, skill/stat, cut/blunt/bleed and a graze path. | Measure controller motion in meters/second, gate attacks by a deliberate combat state, and use swept contact tests with cooldowns. Route accepted damage through game rules. Exact hit volumes, target method and all scaling constants remain unverified. |
| Crossbow combat | **Probable.** GunClass::shoot IAT call 0xa7b8; shot trace 0xa81e; branches for aim cone, absent target and not-ready cooldown. Skill influences a bounded cooldown calculation. | Separate aim, trigger edge, target selection and weapon readiness. Use the game's firing path and cooldown/ammunition state. Do not treat a visual projectile as a completed attack. |
| Pickup and world interaction | **Probable.** Pickup reference 0xa3a2; sphere-query/task APIs; traces for gaze-selected buildings, characters, downed characters and empty selections. | Resolve targets through the game, distinguish hand-proximity pickup from gaze interaction, and submit valid task/context actions. Expose an explicit failure when no eligible target exists. |
| Conversations | **Probable.** Dialogue event/range imports; activateResponse calls 0x90ea and 0x91a1. Owner selection, opening/closing the dialogue window, response navigation and trigger/button confirmation appear in traces. | Start dialogue only for an eligible nearby target. Make every response reachable in VR and preserve conversation ownership. Suppress combat input while a dialogue control has focus. |
| HUD and modal windows | **Probable.** HUD-state references 0x8df0, 0x8e6f, 0x8f64. Labels cover inventory, stats, character, trade, dialogue and response windows. | Preserve visibility state; opening a required window must reveal the UI. Closing a conversation must not hide an inventory/trade window that remains open. |
| Laser pointer and clicks | **Probable.** Laser-click reference 0x9799; MyGUI injectMouseMove/Press/Release imports and startup hooks. Both mouse-button routing and game-generated press/release observation exist. | Raycast to a UI surface, convert to pixels, then deliver one coherent down/move/up sequence. Keep UI and world click ownership explicit. Test left and right clicks independently. |
| Dragging and UI recovery | **Probable.** Drag-summary reference 0x9b0e; context-menu relocation 0x6542; focus-change/off-screen-window traces. | Maintain capture through a drag; avoid duplicate world clicks. Keep context menus and modal windows within the VR surface. Track focus changes and release held buttons on cancellation. |
| Haptics | **Probable.** Host export 0x4680 validates hand index/session/action, converts duration and clamps amplitude before an XR call. Optional haptics lookup supports older hosts; firing/not-ready branches call that pointer. | Cache hand haptic actions, clamp amplitudes, use bounded durations, and tolerate inactive devices. Absence of vibration must not block gameplay. |
| Runtime recovery | **Probable.** Runtime diagnostics identify adapter mismatch, sleeping/unavailable headset, failed initialization, session transitions and approximately ten-second retries. | Report actionable runtime errors, release incomplete frames, and retry with bounded backoff. Do not corrupt the desktop renderer when XR cannot start. |

## Host exports

| Symbol | Host RVA |
| --- | --- |
| KVR_Host_Haptic | 0x4680 |
| KVR_Host_Init | 0x4730 |
| KVR_Host_Log | 0x4760 |
| KVR_Host_SetMode | 0x4780 |
| KVR_Host_Shutdown | 0x47f0 |
| KVR_Host_SubmitEye | 0x4800 |
| KVR_Host_Update | 0x4860 |

The plugin resolves these names dynamically. Its own export is `?startPlugin@@YAXXZ`. These names are interoperability evidence, not a recovered source API.

## Serialized settings

The settings writer begins at plugin RVA 0x6740. It emits `iniVersion=2` and these 31 names:

```
eyeHeight worldScale cursorGain handScale handDrop nearClip
swingSpeed swingDamage ipdScale eyeFactor useSkeletonHeight
flipPitch flipRoll swapEyes handMesh handMaterial fleshTexture
fistPitch fistYaw fistRoll fistSize weaponModelSwap realMouse
fullControl uiRescue clickMode dragSafe windowClicks hudEcho
cursorMode uiCamLock
```

Some values are compiled constants in this writer: worldScale ≈8.55, cursorGain 800, nearClip ≈0.8, swingSpeed ≈0.45, swingDamage 12, ipdScale 1, fistPitch 90. These are **serialized values in this build**, not proof that editing every INI field changes behavior or that they are correct defaults for our port. The writer also emits several fixed boolean/integer values.

## Limits and follow-up

- Ghidrust provided strings, imports, xrefs and disassembly. Some function bounds were incomplete and one disassembly stopped at an unsupported instruction. PE exception-table boundaries and Capstone disassembly were used to cross-check the selected blocks; no decompiler output became implementation code.
- Zero xrefs from a particular query does not prove absence. For example, direct response-selection trace queries were empty, while imported activateResponse calls were found twice.
- No proof yet of full-body IK, two-handed grip solving, room-scale collision, two-eye UI occlusion, all weapon classes, save/load safety or stable gameplay performance.
- This inventory covers the supplied files. It is not an exhaustive behavioral reconstruction of every execution path.
- Next experiments: loaded-character movement, each combat mode, modal UI/drag sequences, tracking loss, and one captured game frame through every deferred rendering stage.
