# Launcher

The launcher installs, updates, repairs and starts the game. Download it from the [latest release](https://github.com/thedavidweng/warzone-mobile-recomp/releases/latest). It is available for Macs with Apple Silicon and macOS 14.4 or later. On other systems, [build by hand](building.md).

- [Install](#install)
- [Updates](#updates)
- [Repairs](#repairs)
- [Files](#files)
- [Work on the launcher](#work-on-the-launcher)

## Install

macOS blocks the launcher the first time. [First start on macOS](../README.md#first-start-on-macos) explains how to open it.

| Setting | Meaning |
| --- | --- |
| Game file | Your copy of the official 4.5.2 APK. Keep it: updates of the game are built from it |
| Install in | The folder for the build, the content and your saves. An external drive works too |
| Game content | Downloaded from Activision's servers, or a copy you made earlier with [`cdn_backup.py`](building.md#game-content). The launcher uses a copy where it is, so keep it there |
| Downloads | What to download now. See [Choose the downloads](#choose-the-downloads) |

Building keeps most of the processor busy. You can close the window meanwhile. If you quit the launcher, the work stops, and **Continue installing** goes on from there.

A full installation takes about 34 GB on a drive with 4 KB clusters, the usual size for APFS, NTFS and ext4. The launcher asks for 38 GB to have some room:

| Part | Size |
| --- | --- |
| Downloads, 480,000 files | 28 GB |
| Generated C code and compiled parts | 4.7 GB |
| Your APK, unpacked | 1.9 GB |

The APK is small because the original game downloads its maps and textures after you install it. The launcher does the same.

The launcher downloads Python, SDL and MoltenVK into the game's folder and checks them against fixed SHA-256 sums. The compiler comes from Apple's command line tools.

### Choose the downloads

| Part | Size | Without it |
| --- | --- | --- |
| Lobby, multiplayer and Rebirth Island | 10 GB | Always downloaded: the game does not start without it |
| Verdansk | 2.6 GB | The map cannot be played |
| Textures | 8.5 GB | The game downloads each texture when it first shows it, so it needs the servers while you play |
| Operator and weapon skins | 7.2 GB | The same as for textures |

The smallest installation needs 20 GB of free space. To add a part later, choose **Download** next to it in the launcher.

### Drives

| System | Recommended |
| --- | --- |
| macOS | APFS. macOS can only read NTFS drives, so the game cannot be installed on them |
| Windows | NTFS |
| Linux | ext4 or another Linux file system |

The launcher warns you about other formats, but lets you continue. An exFAT drive can take 80 GB for the content instead of 28 GB, because the game has about 480,000 files and each takes at least one cluster, often 128 KB.

Connect an external drive before you open the launcher. Do not rename the drive or move the folder: the game is started by its full path.

## Updates

The launcher looks for a new version of itself once a day and asks before it installs one. Updates are signed.

A new launcher can contain newer game code. It then shows **Update the game**, which builds only the parts that changed. You can keep playing the old build until then.

## Repairs

| Problem | Repair |
| --- | --- |
| A map does not load | **Check game content** compares every map with its checksum and downloads damaged or missing files again |
| Wrong colors or flickering | **Clear prepared graphics** removes the shaders saved by the game. The next matches start slowly again |
| The game does not start | **Build again** builds the game from nothing. Settings and saves stay |

## Files

**Open folder** shows the game's folder:

| Path | Content |
| --- | --- |
| `run/` | The game, its settings and saves. `run/launch.sh` starts it without the launcher |
| `content/` | Downloaded game content |
| `tools/` | Python, SDL and MoltenVK |
| `translated/`, `build/` | Generated code. The next update is slow without them |
| `launcher.log`, `run/game.log` | Logs of the last installation and the last start |

To remove the game, delete this folder. The launcher keeps its own settings in `~/Library/Application Support/Warzone Mobile Recompiled`.

## Work on the launcher

The launcher is a Go program in `launcher/` with a [MyGo](https://github.com/egoist/mygo) interface. It runs the same Python scripts as a build by hand.

```sh
cd launcher
go tool mygo build -skip-dmg     # builds the app into dist/
go tool mygo generate            # after a change in locales/
WZM_SHOTS=/tmp go test ./internal/view   # saves a picture of every page
```
