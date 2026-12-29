# Launcher

The launcher installs, updates, repairs and starts the game. Download it from the [latest release](https://github.com/thedavidweng/warzone-mobile-recomp/releases/latest). It is available for Macs with Apple Silicon and macOS 14.4 or later, and for Linux on x86-64, including the Steam Deck. On other systems, [build by hand](building.md).

- [Install](#install)
- [Steam Deck](#steam-deck)
- [Controllers](#controllers)
- [Updates](#updates)
- [Repairs](#repairs)
- [Files](#files)
- [Work on the launcher](#work-on-the-launcher)

## Install

macOS blocks the launcher the first time. [First start on macOS](../README.md#first-start-on-macos) explains how to open it.

| Setting | Meaning |
| --- | --- |
| Game file | Your copy of the official 4.5.2 APK. Keep it: updates of the game are built from it |
| Location | The folder for the build, the content and your saves. An external drive works too |
| Content | Downloaded from Activision's servers, or a copy you made earlier with [`cdn_backup.py`](building.md#game-content). The launcher uses a copy where it is, so keep it there |
| Check boxes under **Content** | What to download now. See [Choose the downloads](#choose-the-downloads) |

Building keeps most of the processor busy. You can close the window meanwhile. **Pause** stops the work, and so does quitting the launcher. **Continue** goes on from there.

A full installation takes about 34 GB on a drive with 4 KB clusters, the usual size for APFS, NTFS and ext4. The launcher asks for 38 GB to have some room:

| Part | Size |
| --- | --- |
| Downloads, 480,000 files | 28 GB |
| Generated C code and compiled parts | 4.7 GB |
| Your APK, unpacked | 1.9 GB |

The APK is small because the original game downloads its maps and textures after you install it. The launcher does the same.

The launcher downloads its build tools into the game's folder and checks them against fixed SHA-256 sums:

| System | Downloaded | From the system |
| --- | --- | --- |
| macOS | Python, SDL2, MoltenVK | Apple's command line tools |
| Linux, x86-64 | Python, LLVM, Debian 11's headers and libraries, SDL2's headers | SDL2, and GTK 4.14 or later for the launcher itself |

### Choose the downloads

| Part | Size | Without it |
| --- | --- | --- |
| Lobby, multiplayer and Rebirth Island | 10 GB | Always downloaded: the game does not start without it |
| Verdansk | 2.6 GB | The map cannot be played |
| Textures | 8.5 GB | The game downloads each texture when it first shows it, so it needs the servers while you play |
| Operator and weapon skins | 7.2 GB | The same as for textures. They need the textures |

The smallest installation needs 20 GB of free space. To add a part later, select it on the launcher's home page.

### Drives

| System | Recommended |
| --- | --- |
| macOS | APFS. macOS can only read NTFS drives, so the game cannot be installed on them |
| Windows | NTFS |
| Linux | ext4 or another Linux file system |

The launcher warns you about other formats, but lets you continue. An exFAT drive can take 80 GB for the content instead of 28 GB, because the game has about 480,000 files and each takes at least one cluster, often 128 KB.

Connect an external drive before you open the launcher. Do not rename the drive or move the folder: the game is started by its full path.

## Steam Deck

> [!NOTE]
> Nobody has reported playing on a Steam Deck yet. The build is tested on Linux without a compiler, which is what SteamOS is.

1. In Desktop Mode, download the `.AppImage` from the [latest release](https://github.com/thedavidweng/warzone-mobile-recomp/releases/latest) and copy your APK to `Downloads`.
2. Right-click the AppImage, open **Properties > Permissions** and select **Is executable**.
3. In Steam, select **Games > Add a Non-Steam Game to My Library > Browse** and choose the AppImage.
4. Return to Game Mode and start it from **Non-Steam**. Installing and playing work there with the controller alone.

Keep the Deck plugged in while it installs. In Game Mode the launcher has no log or folder buttons, because these need a desktop.

## Controllers

The launcher works with any controller that the system knows as a gamepad:

| Button | Action |
| --- | --- |
| D-pad, left stick | Move |
| A, Menu | Select |
| B | Back |
| LB, RB | Home, Repair |

The arrow keys, `Enter` and `Esc` do the same. A file chosen with the controller is picked in the launcher instead of the system's dialog.

In the game, press View and Menu together for the [game menu](playing.md#start-a-match).

## Updates

The launcher looks for a new version of itself once a day and asks before it installs one. Updates are signed.

A new launcher can contain newer game code. It then shows **Update the game**, which builds only the parts that changed. You can keep playing the old build until then.

## Repairs

These are on the **Repair** page:

| Problem | Repair |
| --- | --- |
| Maps do not load | **Check content** compares every map with its checksum and downloads damaged or missing files again |
| Wrong colors or flickering | **Clear graphics** removes the shaders saved by the game. The first match on each map stutters again |
| The game does not start | **Rebuild** builds the game from nothing. Settings and saves stay |

## Files

**Open folder** shows the game's folder:

| Path | Content |
| --- | --- |
| `run/` | The game, its settings and saves. `run/launch.sh` starts it without the launcher |
| `content/` | Downloaded game content |
| `tools/` | Python and the other build tools |
| `translated/`, `build/` | Generated code. The next update is slow without them |
| `launcher.log`, `run/game.log` | Logs of the last installation and the last start |

To remove the game, delete this folder. The launcher keeps its own settings in `~/Library/Application Support/Warzone Mobile Recompiled` on macOS and `~/.config/Warzone Mobile Recompiled` on Linux.

## Work on the launcher

The launcher is a Go program in `launcher/` with a [MyGo](https://github.com/egoist/mygo) interface. It runs the same Python scripts as a build by hand.

```sh
cd launcher
go tool mygo build -skip-dmg     # builds the app into dist/
go tool mygo generate            # after a change in locales/
go tool mygo build -platform linux/amd64
WZM_SHOTS=/tmp WZM_LANG=en go test ./internal/view   # saves a picture of every page
```
