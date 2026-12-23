# Experimental candidate: installation and rollback

This is a local experimental candidate, not a verified playable release.
Physical headset acceptance, broad gameplay and controller-directed turret
aiming/firing have not passed. Hand closure is on by default and has been reviewed
only on the human-male Iron Club fixture. The supplied
INI leaves experimental stereo disabled; enabling it is an explicit diagnostic
opt-in. Consult the source archive's acceptance matrix before testing.

## Package contents and prerequisites

Keep all three matching archives together: `OpenKenshiVR-experimental.zip`,
`OpenKenshiVR-source.zip` and `OpenKenshiVR-dependency-source.zip`.
`RELEASE-MANIFEST.json` records the exact clean source commit, paired DLL hashes,
source archive hashes, build receipt, supported executable and experimental
status. Each archive has its own file inventory and SHA-256 checks. Do not mix
modules from different candidates. No installer runs when extracting them.

The binary archive contains only the project's two DLLs, the modelled VR gear
in `OpenKenshiVR/gear/`, default INI, these instructions, manifest and license
notices. It contains no game executable,
assets, saves, reference-mod DLLs, compiler, SDK DLLs or Microsoft runtime.
The OpenXR loader is statically linked and requires no separate loader DLL.
Dependency sources retain their upstream licenses; no game-fix shader collection
or precompiled dependency library is included in the source bundle.

Requirements:

- A separately owned Steam Kenshi 1.0.68 installation. Its `kenshi_x64.exe` MD5
  must be `8A03C256F0DA1555D9CCEB939B41530A`. The private compatibility copy must
  become `DF4A5A7EF8A29DEB24B70E7B7F4A222A`; other builds are unsupported.
- Windows x64, D3D11, Steam running under the same user as the game, and an x64
  OpenXR runtime on the same GPU. Select the headset runtime through its normal
  software; these scripts do not change system runtime registration.
- Microsoft Visual C++ v14 x64 runtime and Universal CRT for the host
  (`MSVCP140`, `VCRUNTIME140`, `VCRUNTIME140_1`), and VC++ 2010 x64 runtime for
  the native adapter (`MSVCP100`, `MSVCR100`). Use Microsoft or the owned game's
  prerequisite installers. Do not download loose replacement DLLs.
- The owned game's OGRE/MyGUI runtime and separately acquired RE_Kenshi 0.3.5
  loose runtime/compatibility tools. These are not redistributed in this package.
- PowerShell and sufficient space for a private test directory. No compiler is
  required to install the prebuilt pair. Building the source has the separate
  VC100/VS2022 prerequisites described in `docs/development.md`.

## Reversible installation into a private owned-game copy

Close the isolated game before any staging step. Extract the project source
archive into a new work directory and the binary archive into a separate package
directory. Verify the binary files against `RELEASE-MANIFEST.json`, then copy
only `OpenKenshiVR.dll` and `OpenKenshiVR_Game.dll` into the work directory's
`build/Release/`. Copy the five `OpenKenshiVR/gear/*.okg` files into
`build/Release/gear/`. Without them simpler built-in shapes appear. Keep the supplied default INI at `config/OpenKenshiVR.ini`.

Acquire `RE_Kenshi_v0.3.5_loose.zip` from the upstream
[v0.3.5 release](https://github.com/BFrizzleFoShizzle/RE_Kenshi/releases/tag/v0.3.5).
Its SHA-256 must be
`02245EC39C3A33872579E5D48067619223DFAA63D12B5329AA92D97532A46D6B`.
Extract it into `.deps/RE_Kenshi_v0.3.5_loose/` so `tools/courgette64.exe` and
`install/` are present. The source setup script can also obtain this exact
archive, but additionally downloads development SDK dependencies.

Run from the work directory, replacing the example with the owned game's path:

```powershell
.\scripts\stage-game.ps1 -GameDirectory 'PATH\Kenshi'
```

This prepares `local/game-run/`, checks both executable fingerprints, disables
autosave in the private copy and stages the complete module pair with stereo
off. It does not patch or replace the original installation. Game data folders
are read-only-by-policy junctions to the owned assets: never edit through them.
Initial staging and later updates reject an active isolated process and retain
previous paired files under `local/stage-history/`.

To opt into a headset diagnostic run after checking the known limitations:

```powershell
.\scripts\stage-build.ps1 -Stereo
.\scripts\check-game-run.ps1 -UseSystemRuntime
.\scripts\run-game.ps1 -UseSystemRuntime -SkipLauncher
```

The launch check validates the staged pair, manifest, configuration, Steam and
runtime prerequisites. Passing it is not game or headset acceptance. Use a
private copy of a save, or an explicitly disposable test game. Pass
`-RigHandCurl:$false` to compare against open hands.

To disable VR, close the isolated process and run `stage-build.ps1` without
`-Stereo`; this restores the passive default INI. To return to the original
game, launch the untouched original installation normally. To test an earlier
candidate, replace both files in `build/Release/` with its matching pair and
stage them together after stopping the isolated game. Preserve private saves
before removing the work directory. Never delete or modify the owned data
targets through the junctions.

## Preparing the local candidate

Commit the intended source first. The following steps build and package without
staging, launching, publishing or modifying a game:

```powershell
.\scripts\build-candidate.ps1   # needs Blender; add -Blender PATH if it is not found
python tests/source_policy_tests.py
python tests/capture_motion_tests.py
python tests/candidate_package_tests.py
python tools/source_policy.py --history
python tools/package_candidate.py --output-directory dist/experimental-COMMIT
```

Use a new output directory. The packager requires the clean-build receipt and
exact paired hashes, rejects a dirty source tree or modified dependency checkout,
and reads project/dependency sources from pinned Git blobs. Boost headers come
from the hash-checked dependency archive; its packaged binary libraries are
excluded. Only the two compiled 3Dmigoto sources and their required headers and
notices are retained. The dependency manifest records every selected source file.
The compiler and native import libraries remain external build prerequisites.

The receipt builder expects the clean pinned Git checkouts at
`.deps/OpenXR-SDK`, `.deps/minhook`, `.deps/3Dmigoto` and `.deps/KenshiLib`, as
identified by `THIRD_PARTY.md`; it sets the three CMake FetchContent source
overrides explicitly. It checks the extracted Boost headers against the pinned
release ZIP before and after building. Pass `-Python PATH\python.exe` if Python
is not on PATH. A dependency-source archive is source evidence, not a replacement
Git checkout for producing a new clean-build receipt.

To build from the supplied source archives, extract the dependency archive into
an independent directory. Point `FETCHCONTENT_SOURCE_DIR_OPENXR`,
`FETCHCONTENT_SOURCE_DIR_MINHOOK` and `FETCHCONTENT_SOURCE_DIR_MIGOTO` at its
`OpenXR-SDK`, `minhook` and `3Dmigoto` folders when configuring CMake. The native
adapter's header paths correspond to `KenshiLib` at `.deps/KenshiLib`, and
`Boost-1.60.0/boost` at `.deps/KenshiLib_Examples_deps/boost_1_60_0/boost`.
The normal SDK setup downloads the pinned public headers and import libraries;
the included public `Libraries/ogre/OgreMain_x64.def` also preserves OGRE's
import interface. Microsoft toolchains/SDKs and external game runtime/import
libraries remain prerequisites. This bundle does not claim to rebuild the
external KenshiLib runtime itself: its upstream project separately requires the
`m417z/minhook` multihook fork. That runtime DLL is not redistributed here.

Keep the matching project/dependency source archives and notices with any later
distribution. Packaging is a local artifact-integrity check, not publication
authorization, native feature acceptance or a general license clearance for
additional files. Project source and dependency source preserve their respective
licenses; see `LICENSE`, `THIRD_PARTY.md` and the dependency-source manifest.
