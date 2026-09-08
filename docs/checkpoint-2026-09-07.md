# Development checkpoint: 2026-09-07

Work stopped at the user's request. This is a resumable development checkpoint,
not full game or headset acceptance. The prior revision was `adb51b5` on `main`.
The feature requirements and unfinished coverage remain in [acceptance.md](acceptance.md).

## Implemented

- The menu stays on the left forearm. The right controller owns wrist hover and
  clicks; left tracking loss hides the surface and releases held interaction.
  Native shortcuts no longer also fire while the pointer owns UI input.
- First-person visibility uses private index buffers derived from the selected
  character's native limb weights. Head/torso bones and original geometry stay
  intact; shadow passes and other cameras receive the complete original draw.
  Equipped-item geometry is retained. Unknown geometry reports a native fallback.
- Stereo clip transforms cancel the large native scene translation before
  projection. Geometry-shader signatures preserve packed component masks.
- Deferred lighting accepts valid near geometry and reconstructs positions from
  each current eye's projection and pose. Native depth is radial from the center
  camera, so reconstruction intersects the eye ray with that distance sphere.
  The main light also writes depth using the eye projection. Unsupported shader
  forms fail explicitly.
- A simulator motion recorder saves both submitted eyes, frame/pose joins,
  module hashes and videos. It uses the isolated runtime's semantic pose files.

## Verification and limits

Both host and native adapter Release builds succeeded. All five CTest cases pass,
including GPU reconstruction/depth checks with asymmetric, rotated eyes and
negative cases for the previous projection and near-depth errors. Native rig
tests passed wrist bases, arm targets, turn pivots and equipped/support grip math.

The owned shader audit inventoried 144 programs: 143 native programs compiled and
all 143 stereo variants were created successfully. `RTWBuild_FS` fails its
original compiler loop-unrolling check; it is not counted as a successful variant.
Shader creation and synthetic GPU tests do not establish in-game visual parity.

The latest staged build was launched successfully in the isolated test game.
The checkpoint test process was stopped after capture and its log was preserved.
Nine paired final-eye captures join their input/game frame IDs (frames 6974 through
7061, PID 32336). Both eyes at the north, south and neutral poses were reviewed.
The world, sky, hands and left forearm panel are visible. Looking down exposes
cut shoulder edges and incomplete legs/clothing. No recognizable complete player
shadow was established from these captures. Shadow preservation is implemented
at draw selection, but its final visible result remains unproven.

A prior build demonstrated a right-controller click on the left forearm's native
inventory button, opening a separate inventory window. Its full UI coverage and
readability remain unproven. A 30.5-second, 122-pair motion recording belongs to an
earlier body filter and lighting build; it must not certify this checkpoint.
Physical headset testing and the requested complete feature demo are outstanding.

## Private evidence

All paths below are relative to the repository and remain ignored. Captures and
owned shader material must not enter source commits or public source packages.

- `local/reviews/20260907/shadow-eye-rays-checkpoint/`: latest nine eye pairs,
  immutable metadata, pose steps, module manifest and saved runtime log.
- `local/reviews/20260907/left-wrist-click/`: earlier native inventory click,
  frames 8934/8942/8964; surface count increases from two to three.
- `local/reviews/20260907/left-wrist-interaction/`: left mount/right hover views.
- `local/reviews/20260907/head-motion-limb-view-2/`: earlier 30.5-second motion
  recording with both eyes; visible body defects remain.
- `local/shader-audit-radial-final/report.json`: 143/143 compilable shader audit.
- `local/game-run/captures/render-43568-8904/`: private lighting diagnosis showing
  the stale narrow native frustum rays that motivated eye reconstruction.

Latest captured module SHA-256 values:

```text
OpenKenshiVR.dll       9281497210CF477C7262F153519FFA319A9B00545CB9333DBFC9523F0A7E0713
OpenKenshiVR_Game.dll  09794C5843B2867375212C6666396EBC7C28D04C93D59C5C4A20E407D8FECAE1
```

## Resume

First resolve the cut shoulder/clothing geometry and visibly verify the full
character shadow while head and hands move independently. Preserve full native
shadow geometry throughout. Then record at least 30 seconds from both submitted
eyes on the resulting build and continue the feature acceptance matrix. Do not
substitute flags or shader compilation for visible acceptance.

The owned test save is `okvr-test-vanilla-20260905`. From the repository root:

```powershell
cmake --build build --config Release
.\scripts\build-game-adapter.ps1
ctest --test-dir build -C Release --output-on-failure
.\scripts\test-native-rig.ps1 -GamePath 'D:\code\KenshiVR\local\game-run'
.\scripts\stage-build.ps1 -Stereo
.\scripts\run-game.ps1 -RuntimeManifest 'D:\code\fnvvr\local\OpenXR-Simulator\bin-durable\openxr_simulator.json' -SkipLauncher -TestSave 'okvr-test-vanilla-20260905'
```

Only the isolated game and its `sim-data` directory are writable test targets.
Do not modify the shared simulator runtime or owned game-data junction targets.
Use semantic simulator poses/actions and final-eye requests; no desktop input,
window focus manipulation or UI control. Set both controllers to `space: local`
after each launch before independent head motion. Initial shader compilation may
delay command acknowledgements; check the actual applied frame before retrying.
Immutable per-frame capture JSON survives a failed `latest.json` replacement.

Request a fresh loaded-game capture before running
`scripts/capture-simulator-motion.py` with a new output directory. Its current
cleanup can time out before saving the sample index; retain the individual
captures when diagnosing interrupted recordings.
