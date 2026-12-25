# Contributing to OpenKenshiVR

OpenKenshiVR is open source under **GPL-3.0-or-later**. Contributions to project
code use that license. Keep upstream notices and document every new dependency
with its source revision and license in [THIRD_PARTY.md](THIRD_PARTY.md).

Contribute independently written source, build scripts, synthetic tests and
documentation. Do not commit game executables, another mod's DLLs, game data,
meshes, textures, audio, saves, extracted shaders, memory dumps, raw disassembly,
decompiled implementations, compiler packages, private captures or credentials.
Keep local reference observations in ignored `local/`; describe behavior and
public interfaces in project documentation without copying reference code.

Format C++ with `clang-format` 19 and the settings in `.clang-format`. Prefer a
small function with a name over a comment that introduces a block, keep each file
to one concern, and add an abstraction only when two callers already need it.

Before a source change is merged:

1. Explain the behavior changed and the evidence supporting it.
2. Build and run relevant tests with `scripts/build.ps1`.
3. Run `python tools/source_policy.py --history` after staging intended files.
4. For VR changes, distinguish synthetic tests, simulator captures and physical
   headset acceptance. Use both submitted eyes and same-frame pose evidence.

The GitHub workflow audits source and builds the modern host. Software D3D11
tests do not certify a headset, actual GPU performance, the VC100 game adapter,
or every Kenshi weapon and character variant. Native adapter and headset checks
are described in [development](docs/development.md) and [acceptance](docs/acceptance.md).

Package releases from a committed revision with `scripts/package-source.ps1`.
The packager reads Git blobs, audits the ZIP and records every file's hash.
See the [source distribution policy](docs/source-distribution.md).
