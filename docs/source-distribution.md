# Source distribution

The OpenKenshiVR project code is **GPL-3.0-or-later**. `LICENSE` contains the
license text; SPDX headers identify project source files. Third-party notices
and pinned dependency origins are recorded in `THIRD_PARTY.md` and `licenses/`.
Badges describe the license, target platform and experimental status; they are
not certification or evidence of gameplay readiness.

This repository distributes source, build scripts, synthetic tests, configuration
templates, documentation and license notices. Kenshi and its assets remain in
the player's separately owned installation. Windows SDKs, Microsoft compilers
and engine runtime libraries are external build/runtime requirements, and are
not included in our source package. The mod is not a standalone open engine and
is not affiliated with or endorsed by Lo-Fi Games or the reference mod author.

## Package boundary

`local/`, `.deps/`, `build/`, `dist/`, supplied reference DLLs/configuration,
game data, saves, extracted shaders, captures, videos and raw reverse-engineering
output are excluded. The only permitted illustration is the original, hand-written
`docs/horizon.svg`, pinned by SHA-256. `tools/source_policy.py` checks all tracked files and can
check every reachable Git commit. It rejects unapproved paths, links, submodules,
binary content, oversized files, missing source notices and common credential
patterns. The default audit reads the Git index, so stage intended source before
auditing it; an index pass does not cover unstaged edits or new untracked files.
It does not inspect or upload the ignored local game installation.

The source packager requires committed changes and reads the exact Git blobs.
It never recursively copies a working directory. Its manifest records the Git
commit, file sizes and SHA-256 hashes. Nonignored untracked release-source paths
also block packaging, preventing a new implementation file from being silently
omitted. After writing, the ZIP is checked against
both its manifest and that commit. Untracked local files cannot enter the archive.

These checks enforce a distribution boundary; a human provenance review is still
needed for source contributions. Renaming copied proprietary code to `.cpp` does
not grant permission to distribute it. Project implementation must remain
independently written or come from documented compatible open-source sources.

## Releases

Source packages can be published as experimental work with their limitations
clearly stated. For a future binary release, provide the exact corresponding
project and applicable dependency source, build scripts and notices alongside
the binaries; follow the [GPL's source distribution requirements](https://www.gnu.org/licenses/gpl-3.0.html#section6).
Do not ship the original game's executable, assets or another mod's binaries.

The local [experimental candidate workflow](experimental-install.md) emits a
separate binary ZIP plus matching project and dependency source ZIPs. Its
dependency bundle is an explicit exception to the first-party source archive's
path policy: it reads exact clean public Git revisions and the verified Boost
source archive, excludes precompiled libraries and game-fix shader collections,
and records each retained source hash and upstream provenance. The binary ZIP
contains only this project's pair, passive INI, instructions, manifest and
license notices. External game/runtime/SDK/compiler binaries remain excluded.
The workflow requires a clean-build receipt and preserves experimental status;
it neither publishes nor establishes physical-headset or broad gameplay acceptance.

The public repository is https://github.com/nikamigaming-create/OpenKenshiVR.
Its hosted workflow audits source and builds the modern host only. No
headset-pass badge is claimed.
