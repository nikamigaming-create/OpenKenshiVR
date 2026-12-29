# OpenKenshiVR

[![License: GPL v3 or later](https://img.shields.io/badge/license-GPL--3.0--or--later-blue.svg)](LICENSE)
[![Open source](https://img.shields.io/badge/open_source-yes-brightgreen.svg)](CONTRIBUTING.md)
![Platform: Windows x64](https://img.shields.io/badge/platform-Windows_x64-blue.svg)
![API: OpenXR](https://img.shields.io/badge/API-OpenXR-blue.svg)
[![Status: experimental](https://img.shields.io/badge/status-experimental-orange.svg)](docs/acceptance.md)

**An independent, open-source Kenshi VR mod under GPL-3.0-or-later.** You can inspect, modify and redistribute the project source under that license. A separately owned Kenshi installation is required; this source repository includes no game assets, game executables or reference mod binaries. See the [source distribution policy](docs/source-distribution.md).

It is **experimental and not yet verified as a playable mod**. The development build connects Kenshi's compositor to OpenXR, captures live MyGUI pixels, and implements stock arm posing, equipped weapon attachment, movement, melee, crossbow and contextual input paths. In-game testing is exposing rendering and native ABI defects; implementation does not mean these features have passed acceptance.

## Build

Requires Visual Studio 2022 C++ Build Tools, a Windows SDK, CMake 3.24+, Git, and internet access for pinned source dependencies.

Python 3.9+ is required for source auditing and packaging. The [GitHub workflow](.github/workflows/source.yml) runs these checks and the modern Windows build on every push.

```powershell
.\scripts\build.ps1
```

Outputs include `build/Release/OpenKenshiVR.dll`, `okvr_probe.exe`, `okvr_shader_audit.exe`, and the test executables, all x64. The plugin submits supported game frames to OpenXR when experimental stereo is enabled. The default configuration leaves it disabled.

The separate `OpenKenshiVR_Game.dll` uses the VC++ 2010 ABI required by KenshiLib, OGRE and MyGUI. See [development setup](docs/development.md) for pinned dependencies and local compiler setup. No C++ containers, allocators or ownership cross the modern/VC100 module boundary.

## Simulator

The probe needs a D3D11 OpenXR runtime on the same GPU. Its instanced renderer requires vertex-stage render-target array indexing. The local verification used the existing OpenXR-Simulator build; no system runtime registration was changed.

```powershell
.\scripts\run-simulator.ps1 -RuntimeManifest 'PATH\openxr_simulator.json' -Frames 240 -ExerciseInput
```

`-ExerciseInput` uses the file-control protocol of the patched local OpenXR-Simulator. Omit it for another runtime. Output includes left/right eye captures, pose/input traces, GPU timings and a pass/fail result. Environment overrides apply only to the launched process tree and are restored afterward.

The latest verified run completed 240 stereo frames and received head/aim poses, trigger, grip, thumbstick, face buttons, stick click and menu states through OpenXR. The runtime accepted a haptic request; invalid hand/duration requests were rejected locally. This does not prove physical vibration or headset playability.

Headless GPU tests check both array layers, per-eye and shared texture samples, mip loads, dimensions, immediate constants, packed shader semantics, clip transforms and separate depth occlusion. Interaction tests check VR UI clicks, dragging, scrolling and focus/tracking cancellation. These tests do not operate desktop apps or the game.

Reliability regressions also cover immediate controller handoff, malformed panel data, XR teardown/restart and capture metadata validation. See the [2026-10-01 polish notes](docs/polish-2026-10-01.md) for the changes, passing checks and remaining acceptance work.

The [2026-10-02 native checkpoint](docs/native-verification-2026-10-02.md) records loaded-game wrist and head motion, a measured eye-camera correction, and a native movement-speed fix. The measured human-male camera no longer shows the previous torso-interior strip. The atmosphere/fog correction passed a matched pose and a 119-pair, 30.282-second sparse head-motion review without the prior band. An opt-in hand-closure candidate subsequently passed sampled head/arm motion and sheath/redraw checks on the human-male Iron Club fixture. Broader grip, performance and gameplay acceptance remain unresolved; this build is not certified for headset play.

## Owned shader audit

```powershell
.\scripts\audit-game-shaders.ps1 -GameDirectory 'PATH\Kenshi'
```

The audit reads local material programs, compiles them and creates transformed shaders on D3D11 without starting Kenshi. On the installed data, 143 of 144 inventoried HLSL programs compiled, and all 143 transformed programs were accepted by the GPU. One original shadow shader failed the compiler's loop-unrolling check; a separate malformed HLSL declaration inherited a GLSL program and was reported outside the manifest. Shader creation is not complete-scene or stereo-lighting validation.

## Design and reference analysis

- [Reference feature map](docs/reference-feature-map.md): weapons, hands, locomotion, dialogue, VR pointer/dragging, UI recovery, haptics, settings and evidence limits.
- [Spatial UI](docs/spatial-ui.md): left-forearm HUD, field journal, leading a squad, the campaign map, packing and trading by hand, movable native windows and current verification limits.
- [Rendering contract](docs/rendering-contract.md): one stereo traversal, GPU-owned images and the remaining Kenshi integration.
- [Acceptance matrix](docs/acceptance.md): all weapon families, GUI, menus and the requested single-eye video; game acceptance remains unproven.
- [Development setup and manual evidence](docs/development.md): build the VC100 adapter and collect the next renderer observations manually.
- `tools/mine_reference.py`: repeatable local PE inventory with hashes, imports, strings and exports; requires Ghidrust and Python pefile.

The original DLLs/configuration in the workspace are reference inputs and ignored by Git. They are not linked, redistributed, or relabeled as our source. Analysis produces neutral behavioral contracts; implementation uses those contracts and public APIs. Equipped items retain the game's meshes, materials, metadata and native damage/ammunition rules. Stock bones drive the hand and attachment implementation; all weapon families, races, clothing and modded variants still require runtime and visual verification. Turrets remain unfinished.

The [spatial controls](docs/spatial-ui.md) include a bracer on each arm,
a field journal, a relief map with carved pieces for your squads, and a physical backpack.
Turn a forearm over and its bracer swings out with your vitals and keys.
Press Y to open the journal. On **Squad**, tap **Open Map** or **Map**.
Tap land to set a personal pin. The red wrist needle points to it even
after you fold the map. Moving a squad requires picking up a name or piece.
On **Rig**, choose the journal size, snap angle, vibration and walking
vignette. Changes are saved beside the plugin in `OpenKenshiVR.user.ini`.

Grip at either shoulder and pull forward to open the pack, or use X or the left
hip gesture. Grip at the chest to pull out the book. Grip moves a loose object
and the stick resizes it. Tap A or X while holding it to toggle carry.

Touch a piece of gear or point at it and hold the trigger to lift it.
Bring it to a clear space and release. Aim at Gear or Bag while holding
an item to reach the other side without setting it down. The bag uses the
selected character's real inventory, equipped slots, backpack cells and
stack quantities. An invalid release leaves the item in place. The book
has live vitals, controls for either bracer and a way to recall the workspace.
The simulator checks used disposable player characters. Physical headset
comfort, all equipment combinations and native menu coverage remain open.

Trading opens a case between you and the trader, and conversations and orders
appear on a slate. All six pieces are original Blender models. In VR the mod
also switches Kenshi to its cascaded shadows, because the default method shows
hard edges in a headset's wide view; see `cascade_shadows` in the configuration.

The vanilla human fixture renders both tracked arms and an Iron Club at its
native hand socket. Draw, sheath and redraw have
been observed in final-eye captures. Metadata from the owned stock male/female
skeletons confirms no articulated finger chains. An experimental closure
candidate derives digit branches from the native mesh. The
human-male Iron Club fixture retained curled fingers and palm contact in both
eyes through sampled head and arm motion, including reach clamping, and reopened
when sheathed. It is on by default; other bodies, proportions, clothing,
weapon families and tracking-loss recovery have not passed that review.
The camera now derives a landmark from the
native character's morphed eyelid region when its topology and Head skin weights
validate; unsupported bodies retain the explicit Head-bone fallback. Only the
current human-male fixture has passed the bounded eye-camera comparison.
The measured atmosphere defect is corrected in the retained motion take; broader
world, weather and postprocessing coverage remains unproven. Complete weapon
coverage and general visual acceptance have not passed.

The native GUI consumer runs after MyGUI's frame event, gated until title-screen initialization completes. It receives bounded POD event packets and cancels stale input. Direct MyGUI shader bindings are captured even outside scene-object scopes. The original HUD is available from the book. The food dial opens the squad page. Native windows retain separate GPU textures and can be pinned to world coordinates. In-game simulator testing has exercised inventory opening, independent panel movement with grip, and the moved window's native close button. Complete drag, scroll, dialogue and menu coverage remains pending. Anatomical alignment, every weapon's lifecycle and physical headset playability remain unverified. Native gameplay actions run on the selected character's simulation update.

The isolated launcher supports a private copy of a save whose name starts with `okvr-test-`. It requests that save after menu initialization without desktop input. See [development setup](docs/development.md). Its opt-in capture directory accepts `capture-request.txt` and writes both final eyes plus submission metadata. Diagnostic captures perform CPU readback and must not be used for performance claims.

`scripts/package-source.ps1` audits the tracked source and reachable history, then creates an archive from the exact committed Git blobs with per-file hashes. The ZIP is checked against that commit. Dependencies, game assets, supplied binaries, build outputs and private evidence are excluded.

The [experimental candidate workflow](docs/experimental-install.md) separately
builds a clean-revision receipt and produces the project DLL pair with matching
project/dependency source archives, default-off stereo configuration, notices
and explicit acceptance limits. It performs no installation or publication.

## License

Our code is GPL-3.0-or-later. See [LICENSE](LICENSE) and [THIRD_PARTY.md](THIRD_PARTY.md). The license does not apply retroactively to the supplied reference binaries or to Kenshi assets. Game assets remain in the player's installation.
