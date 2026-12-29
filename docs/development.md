# Development and evidence

## Native compiler boundary

The modern host and GPU tools use VS2022 x64. `src/game/` uses VC++ 2010 x64 and the
KenshiLib SDK. A versioned, eight-byte-packed POD interface joins the modules.
Every entry checks ABI and packet size before using the fields.

The native build requires `/GL` and `/LTCG`. Without whole-program optimization,
MSVC can pass a local import thunk to `KenshiLib::GetRealAddress`, which asserts
because that address belongs to our DLL. These flags are part of the build script;
the rebuilt hook lookups and successful game startup were checked.

The shipped OGRE Entity differs from the SDK's inline field layout. The rig uses
exported skeleton/sharing accessors and validates the native skip-animation getter
before deriving the only setter field. Do not substitute SDK inline Entity getters.

```powershell
.\scripts\setup-game-deps.ps1 -WithStagingTools
.\scripts\setup-v100.ps1
.\scripts\build-game-adapter.ps1
.\scripts\build.ps1
```

The dependency setup verifies release hashes and the KenshiLib source revision.
It extracts example dependencies without running their administrator setup script.
The Microsoft compiler script verifies the signed compiler update, extracts
MSI/CAB contents locally, and changes no system compiler registration. 7-Zip is
required.

The compiler update omits `ammintrin.h`. Supply `-AmdIntrinsicHeader` from an
installed VS2010/VS2012 toolchain if neither standard location is available. The
header is copied into an ignored local include directory and is not redistributed.
The tested Windows SDK is `Microsoft SDKs/Windows/v7.1A`; override `-WindowsSdk`
when building the adapter if needed. The adapter does not use AMD-specific
intrinsics from that header.

## Current component verification

| Component | Verified evidence | Remaining limitation |
| --- | --- | --- |
| Modern/native builds | VS2022 and VC100 x64 DLLs link; startup and disposable save load succeed after native ABI fixes | Complete native feature acceptance pending |
| OpenXR | 240 synthetic stereo frames, predicted-time head/eyes/hands, expanded actions and haptic API acceptance | No game FPS or physical headset proof |
| GPU stereo conversion | Both layers; samples, loads, dimensions, constants, packed semantics, rasterizer input collisions, transforms and depth occlusion | Loaded-game lighting and geometry defects under investigation; D3D debug layer unavailable |
| Owned HLSL corpus | 143/143 compilable programs transformed and created on D3D11 | Individual shader creation does not prove stage linkage or eye-correct deferred lighting |
| UI interaction | Ray mapping, drag/cancel/scroll component tests; readable native menu pixels in both submitted eyes | Complete native menu and pointer interaction unproven |
| Rig and equipped item | Both native arms and opt-in source-derived closure reviewed through sampled head/arm motion and sheath/redraw on the human-male Iron Club fixture | Other bodies, clothing, weapons, tracking recovery and complete lifecycle acceptance pending; turret implementation incomplete |
| Eye camera | Final native eyelid landmark measured on the human-male fixture; matched both-eye comparison removes the prior torso-interior strip | Other bodies, appearance changes and physical headset acceptance unverified |
| Native movement | Dimensionless input matches open-path distance; bounded wall refusal/slide, back-away and stopping observed | Doors, stairs, slopes, loss recovery, broad traversal and headset comfort remain unverified |

The simulator input test requires the file-command protocol of the existing
locally patched OpenXR-Simulator. Other runtimes can run the probe without
`-ExerciseInput`. Headless mode suppresses that simulator's desktop input polling.

## Isolated game evidence

The isolated test directory is created with:

```powershell
.\scripts\stage-game.ps1 -GameDirectory 'PATH\Kenshi'
```

The script accepts the verified Steam 1.0.68 executable hash and applies the
upstream RE_Kenshi compatibility patch to a private copy, producing the verified
1.0.65-compatible executable. It uses separate configuration and save locations,
and no active data mods for the first diagnostic run. Game data subdirectories are
junctions to the owned install; do not edit files through those junctions.
The original game executable and reference VR DLLs are not replaced.

After building both modules, an authorized isolated run can use:

```powershell
.\scripts\stage-build.ps1 -Stereo
.\scripts\check-game-run.ps1 -RuntimeManifest 'PATH\openxr_simulator.json'
.\scripts\run-game.ps1 -RuntimeManifest 'PATH\openxr_simulator.json' -SkipLauncher -TestSave 'okvr-test-example'
```

Staging prepares both DLLs, the INI and manifest together under
`local/stage-history/`, checks the copied DLL hashes, and renames the previous
files into a rollback archive before replacement. A failed replacement restores
the prior set. It refuses to stage over an active isolated game; exited process
entries do not keep a stopped session locked out. Successful staging and the
active-process guard have been exercised locally. Staging does not launch the
game, and retained archives remain private development artifacts.
Initial `stage-game.ps1` preparation also rejects an active isolated game and
requires both built modules before copying game files. It reuses the same paired
transaction for its final module installation; rerunning setup does not bypass
the module guard. Initial preparation leaves experimental stereo disabled;
use `stage-build.ps1 -Stereo` explicitly for an authorized diagnostic run.

Copy an owned save to that private name first. The launcher requests its normal
load only after title-screen initialization; it does not generate desktop input.
OpenXR environment overrides apply only to the launched process tree. The plugin records:

- `OpenKenshiVR.log`: compatibility, compositor and equipped-character metadata.
- `OpenKenshiVR-render-audit.csv`: two startup frames and three initial loaded
  frames with nested scene/quad scopes, target sizes, camera identity, material
  shader names and GPU-program binding observations.

Run Steam and the isolated launcher as the same Windows user and privilege
level. The prerequisite check detects a stale Steam client registration and
validates the staged module hashes and selected runtime. It does not certify
native gameplay. Recover Steam with its normal exit/start procedure when other
game and VR sessions can be closed; do not patch authentication or registry
values to hide a connection failure.

For headset testing, select the headset's installed OpenXR runtime normally,
then launch with explicit system-runtime selection:

```powershell
.\scripts\check-game-run.ps1 -UseSystemRuntime
.\scripts\run-game.ps1 -UseSystemRuntime -SkipLauncher -TestSave 'okvr-test-example'
```

This clears inherited simulator environment overrides in the child process and
restores the parent afterward; it does not change the system runtime registration.
`-RigBoneInventory` enables a bounded once-per-character/body skeleton metadata
log for native grip diagnosis. It is off by default and does not export geometry.
It also records public posture states, native Head/root height, cached eye height
and appearance identity for measuring posture and body-replacement camera policy.
The measured normal standing/stealth transition refreshes the complete native
camera landmark after a bounded observation window, then blends it over 300 ms.
Same-stance animation does not keep moving that anchor, and the XR reference
is preserved so physical head movement remains independent. This policy does
not cover prone/crawling, ragdoll, initial crouched anchoring or same-object
proportion changes. Use the vanilla `okvr-test-vanilla-20260905` fixture for
the retained local comparison; `okvr-test-20260904` is an older modded save.

The eye landmark is measured once from the final morphed native eyelid region at
the render boundary. Logs distinguish `authored-narrow-eyes-final-bind` from
`head-bone-fallback`. Source membership, final topology, rigid Head weights and
noncollapsed bounds must validate. Do not treat the fallback or success on one
human-male fixture as support for every race or appearance. The factory callback
must not read D3D11 vertex buffers on its loader thread.

`-RigHandGeometry` is a separate, default-off read-only diagnostic. Native
readback now reports nonzero final hand bounds for the measured fixture through
the buffer's virtual `readData` path. It does not create hand closure, and C++
exception handling does not contain native ABI access faults. Hand
closure is on by default; `-RigHandCurl:$false` turns it off. The human-male Iron Club
fixture passed paired-eye closure review through sampled head/arm motion,
including reach clamping, and sheath/redraw. Broader
body, clothing, weapon and tracking-recovery acceptance remains pending.

`setDirectMovement` receives dimensionless direction and stick gain. Native
movement multiplies it by `min(desiredSpeed, maxSpeed)` and its own timestep;
passing velocity double-applies speed. The adapter uses
`stickAmount * (sprint ? 1 : 0.55)` and retains the native speed-order, posture,
stat, collision and simulation-time policies. The supplied squared movement
cap is `(maxSpeed * gain * 0.2)^2`. Component fixtures cover gait, posture,
unit conversion, cadence and invalid/overflow inputs. A bounded native open-path
pulse agrees with expected displacement; it does not establish broad traversal.

`-TurretAudit` enables one passive 30-second trace after two matching native
updates identify the selected, occupied turret. It records at most 160 observations
of native aim requests, readiness values, firing requests/results and reload
state. Ownership changes end the trace. It makes no aim, firing or combat-mode
requests, is off by default and does not establish controller-directed turret
support. Pair observations with visible native projectiles and reload results.

The audit limits each frame to 8,192 rows; dropped rows are explicitly marked.
Experimental hooks preserve one original traversal and redirect supported draws;
the native rig temporarily changes the camera and bones, restoring them after
rendering. Audit frames include file I/O and must not be used for FPS claims.
Startup and initial loaded-game CSV observations have been collected locally.

`-SkipLauncher` successfully applies the saved render configuration in the isolated
installation. This does not verify the renderer-selection dialog in VR.

Write `local/game-run/captures/capture-request.txt` to request a diagnostic pair.
The capture runs after a successful `xrEndFrame` and writes
`pid-P-frame-N-left.bmp`, `pid-P-frame-N-right.bmp`, a matching per-frame JSON,
and `latest.json`. ABI 16 metadata joins the image, input and game frame IDs,
predicted XR display time, controller/eye poses, native wrist solve/clamp errors,
weapon identity, tracking origins and loading/pause state. Physical gear adds
the rendered surface kind, mesh vertex count and per-eye scene
depth availability. While inventory is open the record includes section
dimensions, item identities, quantities, occupied rectangles and any selected
footprint. Its last field is 1 for hover/return, 2 for fit/merge or 3 for
a rejection. The optional `pack_contact_hand` is 1 for left and 2 for
right. During a tab dwell, `turning_flap` replaces the footprint.
Look for `snap_degrees` and `vignette_opacity` on each frame. The active
gear can also report `bands` in XR local metres, `compass_right_ahead`
and `map_course` with two ink coordinates and kind 1 (pin), 2 (walk) or
3 (follow). Use `-FrameTiming` without readback to measure delivery.
Each timing sample includes world, screen, shared and shader compilation
counts from its own frame. Rebuild and stage both DLLs together after a
bridge change. The staging and package checks read `OKVR_GAME_ABI` from
`include/okvr/game_bridge.h`.
See [spatial controls](spatial-ui.md) for the in-game test.
These are actual final eye images. Capture readback can stall a frame; it is not
enabled in the normal shipping path and is unsuitable for FPS measurement.

The adapter's KenshiLib hooks remain resident for process lifetime. Stopping the
plugin cancels queued UI input and disables observations. Do not unload or
replace the native adapter in a running process.

## VR gear models

`python tools/build_gear.py` runs Blender on `tools/gear_blender.py` and writes
`build/Release/gear/*.okg`. `stage-build.ps1` copies them beside the modules.
It needs numpy and Pillow. Pass `--blender PATH` if Blender is not found.

## Filming

`run-game.ps1` provides the capture folder both of these need. The first also
needs a test save. Neither runs in normal play.

- Writing a number from 0.05 to 20 into `game-speed.txt` in the capture folder
  changes the speed of time. Deleting the file restores it.
- A program that creates the pipe `\\.\pipe\openkenshivr-eye` receives every
  submitted left eye: a packed header (magic, width, height, channel order,
  frame, clock) followed by the pixels. See `src/eye_stream.cpp`.

Slow time, keep the nearest real frame for each output frame, and the film
plays smoothly without invented frames. It is not evidence of frame rate.

## Work still needed

Complete final-eye verification of the implemented render, rig, movement, attack
and GUI paths. Eye-dependent deferred reconstruction and lighting, every installed
weapon family, turret interactions and physical controller alignment remain open.

Keep game, simulator and headset acceptance separate. A one-eye film cannot
prove stereo, comfort or frame rate.
