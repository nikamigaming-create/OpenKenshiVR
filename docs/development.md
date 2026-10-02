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
| Rig and equipped item | Native stock skeleton pose succeeds for both arms in a loaded game; identity and metadata paths compiled | Visible arm/grip/weapon acceptance pending; turret implementation incomplete |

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
head anchor after a bounded observation window, then blends it over 300 ms.
Same-stance animation does not keep moving that anchor, and the XR reference
is preserved so physical head movement remains independent. This policy does
not cover prone/crawling, ragdoll, initial crouched anchoring or same-object
proportion changes. Use the vanilla `okvr-test-vanilla-20260905` fixture for
the retained local comparison; `okvr-test-20260904` is an older modded save.

`-RigHandGeometry` is a separate, default-off read-only diagnostic. Its buffer
math is tested, but native readback is unverified. It does not create hand
closure, and C++ exception handling does not contain native ABI access faults.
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
and `latest.json`. ABI 10 metadata joins the image, input and game frame IDs,
predicted XR display time, controller/eye poses, native wrist solve/clamp errors,
weapon identity, tracking origins and loading/pause state.
These are actual final eye images. Capture readback can stall a frame; it is not
enabled in the normal shipping path and is unsuitable for FPS measurement.

The adapter's KenshiLib hooks remain resident for process lifetime. Stopping the
plugin cancels queued UI input and disables observations. Do not unload or
replace the native adapter in a running process.

## Work needed before the requested video

Complete final-eye verification of the implemented render, rig, movement, attack
and GUI paths. Eye-dependent deferred reconstruction and lighting, every installed
weapon family, turret interactions and physical controller alignment remain open.
Correct runtime crashes and visual defects before recording the feature video.

Keep game, simulator and headset acceptance separate. Retain both submitted eyes
for stereo verification, then edit one eye into the requested feature video after
the feature matrix passes. A synthetic scene video would not fulfill that request.
