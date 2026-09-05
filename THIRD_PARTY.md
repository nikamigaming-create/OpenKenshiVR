# Dependencies and source provenance

| Component | Source revision | License/use |
| --- | --- | --- |
| Khronos OpenXR-SDK | f2448a8797c85814aa892efc1ab8707900fbcc78 | Apache-2.0 and applicable upstream component notices; loader linked statically. |
| MinHook | d94c64d32ea37bc4f5ee47d580709f70c6fb6080 | BSD-style upstream license, including bundled decoder notices; linked into the observer. |
| JsonCpp | See OpenXR-SDK's bundled files | MIT; bundled loader dependency, notice preserved. |
| Windows / D3D11 SDK | Installed Visual Studio toolchain | Microsoft SDK headers, import libraries and system/runtime dependencies. |
| KenshiLib headers and exports | 11cd65d557dea76c6540239acf467e0e06e09cf7; runtime/import library v0.5.0 | GPLv3; linked by the separate VC100 game adapter. Its upstream third-party notices also apply. |
| 3Dmigoto shader assembler | 8f329bd94fecc9bbcb9211ffd42a95dd7fe6b43e | GPLv3; only Assembler.cpp and SignatureParser.cpp plus headers. No game fixes, proxy DLL, decompiler or game shader source is packaged. |
| OGRE and MyGUI SDK interfaces | Bundled KenshiLib SDK; release import libraries | MIT notices preserved; runtime libraries remain from the owned game install. |
| Boost 1.60.0 | KenshiLib_Examples_deps v0.1 release archive | Boost Software License 1.0; VC100 header/library dependency. |
| Microsoft VC100 compiler update | KB2519277 official signed download; SHA-256 in setup script | Local build tool only; compiler and supplemental header are not packaged. |
| RE_Kenshi compatibility tools | v0.3.5 loose release; SHA-256 in setup script | Used only to prepare a private owned-game test copy; no patched game executable is packaged. |
| OpenXR-Simulator | Existing local installation | External testing tool, MIT; not packaged. Local patches/runtime version must be recorded with test evidence. |

Primary source repositories:

- https://github.com/KhronosGroup/OpenXR-SDK
- https://github.com/TsudaKageyu/minhook
- https://github.com/BFrizzleFoShizzle/KenshiLib
- https://github.com/BFrizzleFoShizzle/KenshiLib_Examples_deps
- https://github.com/BFrizzleFoShizzle/RE_Kenshi
- https://github.com/bo3b/3Dmigoto
- https://github.com/elliotttate/OpenXR-Simulator

Copied license texts under `licenses/` must accompany binary distribution. Pinned dependency source can be fetched by CMake. Before a public binary release, include the corresponding first-party source, build scripts, applicable dependency sources/notices and the exact release revision. The present workspace is a development prototype, not a published release.
