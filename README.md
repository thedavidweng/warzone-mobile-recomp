# Warzone Mobile Recompiled

Play the final Android release of Call of Duty: Warzone Mobile offline, as a native desktop program.

This project translates the game's ARM64 machine code into C, compiles it for your computer, and replaces the Android parts it depended on with a Vulkan and SDL2 runtime. There is no emulator. You get bot matches, battle royale, mouse and keyboard controls, and LAN play without the official game servers.

![Team Deathmatch on Nuketown, with the console HUD](docs/images/nuketown.jpg)

> [!IMPORTANT]
> This repository contains no game code or assets, and there are no prebuilt downloads. You build the game yourself from your own copy of the official APK. A built copy contains Activision's code, so do not share it.

- [Platforms](#platforms)
- [What you can play](#what-you-can-play)
- [Get started](#get-started)
- [Controls](#controls)
- [Known issues](#known-issues)
- [FAQ](#faq)
- [Documentation](#documentation)
- [Credits](#credits)
- [License](#license)

## Platforms

| Platform | Status |
| --- | --- |
| macOS 14.4+, Apple Silicon | Playable. Developed and tested on an M3 with 16 GB of memory |
| macOS 14.4+, Intel | Untested |
| Windows, x86-64 | Untested with 4.5.2. The build script supports it through llvm-mingw |
| Linux, x86-64 | Untested. The runtime's C code compiles on Ubuntu 24.04, but nobody has reported running the game |
| Linux, arm64 | Does not build yet ([#16](https://github.com/thedavidweng/warzone-mobile-recomp/issues/16)) |

If you try an untested platform, please [open an issue](https://github.com/thedavidweng/warzone-mobile-recomp/issues) and say how far you got.

The supported game version is **4.5.2.22729281**, the final release. Version 3.10.0.19854920 is kept as a reference. Other versions are not recognized; see [supported builds](docs/targets.md).

## What you can play

- **Multiplayer maps with bots:** Nuketown, Crash, Shipment, Hardhat and Downtown, in Team Deathmatch, Domination, Hardpoint, Kill Confirmed, Search and Destroy, or Frontline.
- **Battle royale with bots:** Verdansk and Rebirth Island.
- **Survival:** waves of enemies, with a buy station for weapons, equipment and killstreaks.
- **LAN:** one player hosts and another joins from the in-game menu. See [LAN play](docs/lan.md) for what has been tested.

Choose the map, mode, bots and difficulty in the `F10` menu. The same menu has graphics settings and LAN.

| Verdansk | F10 menu |
| --- | --- |
| ![Flying over Verdansk before the drop](docs/images/verdansk.jpg) | ![The Play tab, with map, mode and bot settings](docs/images/play-menu.jpg) |

On an Apple M3 at native Retina resolution, Nuketown Team Deathmatch runs at a median of about 51 FPS with a profile-guided build. Verdansk runs at about 32. [Performance](docs/performance.md) has the full results and how they were measured.

## Get started

You need:

- your own copy of the official 4.5.2 APK (`.apk`, `.apks`, `.apkm` or `.xapk`)
- about 10 GB of free space for the build
- about 27 GB more for a full copy of the game's downloadable content (recommended)

These steps are for macOS. For Windows and Linux, see [Building](docs/building.md).

1. Install the tools and get the source.

   ```sh
   brew install llvm sdl2 molten-vk vulkan-loader pkg-config python
   git clone https://github.com/thedavidweng/warzone-mobile-recomp.git
   cd warzone-mobile-recomp
   ```

2. Check that your APK is a supported version. The output should contain `"matched_target": "4.5.2"`.

   ```sh
   python3 tools/target_detect.py /path/to/warzone_mobile.apkm
   ```

3. Save the game's downloadable content while Activision's download servers are still up. Follow [Game content](docs/building.md#game-content).

4. Build. Keep the output folder outside this repository.

   ```sh
   python3 tools/build_wzm.py \
     --apk /path/to/warzone_mobile.apkm \
     --out /path/to/wzm-build \
     --cdn-dir /path/to/cdn_backup
   ```

5. Start the game, wait for the lobby, then press `F10` and open **Play**.

   ```sh
   /path/to/wzm-build/run/launch.sh
   ```

## Controls

| Input | Action |
| --- | --- |
| `W` `A` `S` `D`, mouse | Move and look |
| Left / right mouse button | Fire / aim |
| `Space`, `C`, `Shift` | Jump, crouch, sprint |
| `R`, `E` | Reload, switch weapon |
| `Esc` | Pause menu |
| Hold `Alt` | Free the mouse cursor |
| `F10` | Graphics, Play and LAN menu |
| `F11` | Fullscreen |

Controllers work too. [Playing](docs/playing.md) lists every key and setting.

## Known issues

- The first time you load a map, its shaders are compiled. Expect a low frame rate, and on macOS possibly a long freeze when you switch maps mid-match ([#17](https://github.com/thedavidweng/warzone-mobile-recomp/issues/17)). Returning to the lobby first avoids the case we saw.
- Multiplayer matches are limited by the CPU, so lowering the render scale barely helps.
- With the console HUD on, battle royale keeps the armor plate button, because it is also the plate counter. Buttons for rarer situations, such as stairs or scopes, may still appear.
- LAN play has only been tested with two copies on one Mac, not between two computers.

[Troubleshooting](docs/troubleshooting.md) covers build, startup and graphics problems.

## FAQ

**Is this an emulator?**
No. The game's code is translated once, when you build. The result is a normal program for your computer.

**Is it a decompilation?**
No. The generated C reproduces the machine code instruction by instruction and is not meant to be read. The functions identified by hand so far are listed in the [symbol table](docs/reverse-engineering.md).

**Can I play online or use my account?**
No. The game runs against a local stand-in for the online services. Progress and purchases from the official game are not available.

**Does it connect to the internet?**
Only for game content. If a texture or model file is missing, it is downloaded once from the official content server and saved. You can [turn this off](docs/playing.md#downloads).

**Where do I get the APK?**
From a device where you installed the game. This project does not host it, and we cannot help you find it.

## Documentation

| Guide | What it covers |
| --- | --- |
| [Building](docs/building.md) | All platforms, game content, build options, profile-guided builds |
| [Playing](docs/playing.md) | Menu, keys, controllers, settings, command-line launch |
| [LAN play](docs/lan.md) | Hosting and joining, test status, diagnostics |
| [Troubleshooting](docs/troubleshooting.md) | Common problems and how to report one |
| [Performance](docs/performance.md) | Benchmark results and method |
| [Architecture](docs/architecture.md) | How the translator, runtime and game-specific code fit together |
| [Reverse engineering](docs/reverse-engineering.md) | Symbol table and Ghidra import |
| [Supported builds](docs/targets.md) | Recognized game versions |

Want to help? Start with [CONTRIBUTING.md](CONTRIBUTING.md).

## Credits

This project is derived from the work of others:

- [Warzone-Mobile-Recompiled](https://github.com/brxnxvv77-prog/Warzone-Mobile-Recompiled) by brxnxvv77-prog. The translator and most of the runtime started there.
- [WZM-4.5.2-offline-source](https://github.com/Pixelgamer4k/WZM-4.5.2-offline-source) by Pixelgamer4k. Parts of the 4.5.2 offline, match and bot logic were ported from it.

It also uses Arm's [astcenc](https://github.com/ARM-software/astc-encoder), AMD [FidelityFX](https://gpuopen.com/fidelityfx-superresolution/), [SDL](https://www.libsdl.org/) and [MoltenVK](https://github.com/KhronosGroup/MoltenVK). The README and documentation layout take cues from [UnleashedRecomp](https://github.com/hedge-dev/UnleashedRecomp) and [ChupathingyCE](https://github.com/ChupathingyCE/chupathingyce).

## License

This project's own work is licensed under the [GNU General Public License v3.0 or later](LICENSE). If you distribute a modified version of it, you must provide its source code under the same license.

Code that came from other projects keeps its own terms, and the two upstream projects above have not published a license. [NOTICE.md](NOTICE.md) lists which files that affects. Read it before you reuse the code.

This is an unofficial project, not affiliated with or endorsed by Activision. Call of Duty and Warzone are trademarks of Activision Publishing, Inc.
