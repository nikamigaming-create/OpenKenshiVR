![OpenKenshiVR — a traveller overlooking a desert settlement at sunset](docs/horizon.svg)

# OpenKenshiVR

**Walk the wastes in first person.** An independent OpenXR mod for Kenshi that puts the compass on your wrist, the squad in a field journal, and the world map in your hands.

[![Windows build](https://github.com/nikamigaming-create/OpenKenshiVR/actions/workflows/source.yml/badge.svg?branch=main)](https://github.com/nikamigaming-create/OpenKenshiVR/actions/workflows/source.yml?query=branch%3Amain)
&nbsp; [Controls](docs/spatial-ui.md) · [Builds](#developer-builds) · [Experimental setup](docs/experimental-install.md) · [Test results](docs/acceptance.md)

> **Experimental** · Requires your own copy of Kenshi on Windows x64. Stereo starts off. Physical headset playability is still unverified.

## Out in the field

| | |
| --- | --- |
| **Turn your wrist** | A bracer swings out over your armour. Touch the blood dial to check wounds, then turn your palm away to fold it back. |
| **Plot a course** | Pull the journal from your chest. Open **Squad → Map** and tap the raised terrain. Fold the map and follow the red needle on your wrist. |
| **Lead the squad** | Pick up a carved squad piece to issue a move order. A personal map pin leaves everyone where they are. |
| **Pack by hand** | Reach over a shoulder, pull the bag forward and lift gear by its loops. An eight-cell sword still needs eight cells of space. |
| **Draw steel** | Tracked arms use your character’s own gear. The first in-game grip checks cover drawing, sheathing and redrawing an Iron Club on one human body. |

[Adjust reach, snap turn and comfort](docs/spatial-ui.md#comfort) · [See the in-game checks](docs/native-verification-2026-10-02.md) · [Explore the gear models](tools/gear_blender.py)

## Developer builds

[Open GitHub Actions →](https://github.com/nikamigaming-create/OpenKenshiVR/actions/workflows/source.yml?query=branch%3Amain) Sign in, pick a successful run and download **OpenKenshiVR-dev-win64** under **Artifacts**. Builds run on each push and nightly at 04:23 UTC. Downloads expire after 14 days.

Inside `host.zip` you’ll find the Windows host DLL, OpenXR probe, shader audit tool and matching sources. **This is a developer build.** Running it in Kenshi also requires the [VC100 game adapter and gear](docs/development.md).

<details>
<summary><strong>Build and test locally</strong></summary>

Install Visual Studio 2022 C++ Build Tools, Windows SDK, CMake 3.24+, Git and Python 3.9+. The first build fetches pinned dependencies.

```powershell
.\scripts\build.ps1
```

The host and tools land in `build/Release`. To try the standalone probe with a D3D11 OpenXR simulator, supply its runtime manifest.

```powershell
.\scripts\run-simulator.ps1 -RuntimeManifest 'PATH\openxr_simulator.json' -Frames 240
```

[Rendering](docs/rendering-contract.md) · [Reference feature map](docs/reference-feature-map.md) · [Contributing](CONTRIBUTING.md)

</details>

---

[GPL-3.0-or-later](LICENSE) · [Third-party notices](THIRD_PARTY.md) · [Source policy](docs/source-distribution.md) · No game assets included. Unaffiliated with Lo-Fi Games.
