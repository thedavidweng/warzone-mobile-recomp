# Warzone Mobile Recompiled

Play the final Android release of Call of Duty: Warzone Mobile offline, as a native desktop program.

This project translates the game's ARM64 machine code into C, compiles it for your computer, and replaces the Android parts it depended on with a Vulkan and SDL2 runtime. There is no emulator. You get bot matches, battle royale, mouse and keyboard controls, and LAN play without the official game servers.

![Team Deathmatch on Nuketown, with the console HUD](docs/images/nuketown.jpg)

> [!IMPORTANT]
> Neither this repository nor its downloads contain game code or assets. The launcher builds the game on your computer from your own copy of the official APK. A built copy contains Activision's code, so do not share it.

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
| Linux, x86-64, including Steam Deck | Untested. The launcher installs the game without a compiler on the system, but nobody has reported playing |
| Linux, arm64 | Untested. The runtime compiles on Ubuntu 24.04 |

If you try an untested platform, please [open an issue](https://github.com/thedavidweng/warzone-mobile-recomp/issues) and say how far you got.

The supported game version is **4.5.2.22729281**, the final release. Version 3.10.0.19854920 is kept as a reference. Other versions are not recognized; see [supported builds](docs/targets.md).

## What you can play

- **Multiplayer maps with bots:** Nuketown, Crash, Shipment, Hardhat and Downtown, in Team Deathmatch, Domination, Hardpoint, Kill Confirmed, Search and Destroy, or Frontline.
- **Battle royale with bots:** Verdansk and Rebirth Island, in Battle Royale, Resurgence, Mini Royale or Buyback.
- **Survival:** waves of enemies, with a buy station for weapons, equipment and killstreaks.
- **LAN:** one player hosts and another joins from the in-game menu. See [LAN play](docs/lan.md) for what has been tested.

Choose the map, mode, bots and difficulty in the `F10` menu. The same menu has graphics settings and LAN.

| Verdansk | F10 menu |
| --- | --- |
| ![Flying over Verdansk before the drop](docs/images/verdansk.jpg) | ![The Play tab, with map, mode and bot settings](docs/images/play-menu.jpg) |

On an Apple M3 at native Retina resolution, Nuketown Team Deathmatch runs at a median of about 51 FPS with a profile-guided build. Verdansk runs at about 32. [Performance](docs/performance.md) has the full results and how they were measured.

## Get started

You need a Mac with Apple Silicon, or a Steam Deck or other x86-64 Linux computer, your own copy of the official 4.5.2 APK (`.apk`, `.apks`, `.apkm` or `.xapk`), and 38 GB of free space, or 20 GB without the [optional downloads](docs/launcher.md#choose-the-downloads).

1. Download the launcher from the [latest release](https://github.com/thedavidweng/warzone-mobile-recomp/releases/latest). On a Mac, open the `.dmg` and move the launcher to Applications. On Linux, use the `.AppImage`; see [Steam Deck](docs/launcher.md#steam-deck).
2. Open it. macOS blocks it the first time; see [First start on macOS](#first-start-on-macos).
3. Drop your APK on the window and select **Install**. The launcher downloads the build tools and the game's content, then builds the game. If Apple's command line tools are missing, it offers to install them.
4. Select **Play**, wait for the lobby, then press `F10` and open **Play**.

![The launcher with the game installed](docs/images/launcher.png)

You can stop the installation and continue later. [Launcher](docs/launcher.md) covers updates, repairs and where the files are.

On other systems, or to build by hand, see [Building](docs/building.md).

### First start on macOS

macOS blocks the launcher the first time because it is not signed with an Apple developer certificate:

1. Open the launcher, then close the warning with **Done**.
2. Go to **System Settings > Privacy & Security**, scroll down to **Security** and select **Open Anyway**.
3. Confirm with **Open Anyway** and your password.

If macOS says that the launcher is damaged, or **Open Anyway** is missing, run this in Terminal and open it again:

```sh
xattr -dr com.apple.quarantine "/Applications/Warzone Mobile Recompiled.app"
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

Controllers work too, in the launcher and in the game: on macOS and Linux, View and Menu together open the `F10` menu. [Playing](docs/playing.md) lists every key and setting.

## Known issues

- The first time you load a map, its shaders are compiled. Expect a low frame rate for a minute or two. On macOS, parts of the map stay invisible until their shaders are ready.
- Computers without a fan slow down as they get warm. On an M3 MacBook Air, limit the game to 60 FPS and lower the render scale to 60%. [Performance](docs/performance.md) has the measurements.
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
The game does, but only for its content. If a texture or model file is missing, it is downloaded once from the official content server and saved. You can [turn this off](docs/playing.md#downloads). The launcher also downloads build tools and checks GitHub for its own updates.

**Where do I get the APK?**
From a device where you installed the game. This project does not host it, and we cannot help you find it.

## Documentation

| Guide | What it covers |
| --- | --- |
| [Launcher](docs/launcher.md) | Installing, updating and repairing the game |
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

- [Warzone Mobile Recompiled](https://warzone-mobile-recompiled.github.io/wzm-releases/) by [Takeru (DevCatLink)](https://github.com/DevCatLink). The translator and most of the runtime started there.
- [WZM-4.5.2-offline-source](https://github.com/Pixelgamer4k/WZM-4.5.2-offline-source) by Pixelgamer4k. Parts of the 4.5.2 offline, match and bot logic were ported from it.

It also uses Arm's [astcenc](https://github.com/ARM-software/astc-encoder), AMD [FidelityFX](https://gpuopen.com/fidelityfx-superresolution/), [SDL](https://www.libsdl.org/) and [MoltenVK](https://github.com/KhronosGroup/MoltenVK). The README and documentation layout take cues from [UnleashedRecomp](https://github.com/hedge-dev/UnleashedRecomp) and [ChupathingyCE](https://github.com/ChupathingyCE/chupathingyce).

## License

This project's own work is licensed under the [GNU General Public License v3.0 or later](LICENSE). If you distribute a modified version of it, you must provide its source code under the same license.

Code that came from other projects keeps its own terms, and the two upstream projects above have not published a license. [NOTICE.md](NOTICE.md) lists which files that affects. Read it before you reuse the code.

This is an unofficial project, not affiliated with or endorsed by Activision. Call of Duty and Warzone are trademarks of Activision Publishing, Inc.
