# Troubleshooting

If you use the launcher, its **Something not working?** section can [repair the game](launcher.md#repairs), and **Open folder** shows the logs: `launcher.log` for the installation, `run/game.log` for the last start.

Without the launcher, the game writes its log to the terminal. To keep it in a file, start the game from the `run` folder like this:

```sh
./launch.sh > wzm_log.txt 2>&1
```

On Windows, use `launch.bat > wzm_log.txt 2>&1` in a command prompt.

- [The APK is not recognized](#the-apk-is-not-recognized)
- [The build fails or runs out of memory](#the-build-fails-or-runs-out-of-memory)
- [The game does not reach the lobby](#the-game-does-not-reach-the-lobby)
- [Parts of a new map are missing or slow](#parts-of-a-new-map-are-missing-or-slow)
- [Graphics errors on macOS](#graphics-errors-on-macos)
- [Textures stay blurry](#textures-stay-blurry)
- [The frame rate is low](#the-frame-rate-is-low)
- [Touch buttons are visible](#touch-buttons-are-visible)
- [Report a problem](#report-a-problem)

## The APK is not recognized

Run `python3 tools/target_detect.py` on the file and compare the Build-ID with the [supported builds](targets.md).

- Other game versions are not supported, even if they are close.
- Modified or re-signed APKs often contain a changed `libgame.so`. Use the official files.
- For a split bundle, `split_config.arm64_v8a.apk` must be included.

## The build fails or runs out of memory

- "Required tool not found" means LLVM is missing. Install the packages in [Building](building.md#requirements) or pass `--toolchain`.
- If the compiler is killed or the computer starts swapping, lower `--jobs`.

## The game does not reach the lobby

A successful start reaches `state=24(Idle)` in the log. On an M3 this takes about 40 seconds.

- Check that your content folder has `shard_cache/`, `cdn_cache/` and `manifest_decoded.json`, and that you built with `--cdn-dir`. See [Game content](building.md#game-content).
- On macOS, stopping at `state=20(FinalizeFileSystemDB)` can mean the system is older than 14.4.

A few error lines are normal. The game's copy protection causes two or three recovered faults at every start, logged as `faulted (SIGSEGV ...) -> recovering`, `[loaddiag] ... ABORTED` and `[drm] ... aborted its call`.

## Parts of a new map are missing or slow

The graphics driver compiles a map's shaders the first time you load it. Later starts are faster because the results are saved in the `run` folder.

On macOS the game keeps running meanwhile. Walls, ground and objects are grey or missing at first and appear one after another. On an M3 most of Nuketown was there after about a minute. The results are saved every minute and when the game exits. After a system update, reading the saved results can take a few minutes. Nothing new is saved until that is done.

macOS keeps its own copy of the compiled shaders and discards it after a system update. The first start after an update is therefore slow again.

## Graphics errors on macOS

For missing geometry, failed pipelines or `VK_ERROR_DEVICE_LOST`:

1. Check that you have macOS 14.4 or later. If you built without the launcher, check that `brew list --versions molten-vk vulkan-loader sdl2` lists all three packages.
2. Start the game with `run/launch.sh`, not the binary itself. The script sets `MVK_CONFIG_USE_METAL_ARGUMENT_BUFFERS=1`, which the game needs.
3. Search the log for errors that mention `vkCreateDescriptorSetLayout` or `OpTypeRuntimeArray`, and include them in your report.

## Textures stay blurry

The detailed files are missing. Allow [downloads](playing.md#downloads) or complete your [local copy](building.md#game-content). Missing files are listed in `cdn_cache/_missing.txt`.

## The frame rate is low

- Press `Shift+F12` to see the frame rate and CPU load. The log has a `[perf]` line every five seconds.
- Set the graphics preset to `native60`.
- Keep the game window in front. macOS slows down windows in the background.
- Try a [profile-guided build](building.md#profile-guided-build).

Computers without a fan slow down as they get warm. There, a lower render scale and an `fps_limit` you can hold help most. See [Heat](performance.md#heat).

## Touch buttons are visible

Set the in-match HUD to **Console** in `F10`, **Graphics**. Battle royale keeps the armor plate button, because it is also the plate counter. Buttons for rarer situations, such as stairs or scopes, may still appear.

## Report a problem

Remove private data from the log first. This replaces local paths, IP addresses, email addresses and tokens:

```sh
python3 tools/scrub_log.py /path/to/wzm-build/run/wzm_log.txt -o /path/to/wzm_log.clean.txt
```

Read the result, then [open an issue](https://github.com/thedavidweng/warzone-mobile-recomp/issues/new/choose) with the last part of it, your system and graphics card, and what you did. Never attach game files.

If you are looking into a crash yourself, compare the guest addresses in the log with `hooks.txt`, `insn_hooks.txt` and `symbols_452.h` in `targets/4.5.2/`.

### Diagnostic screenshots

In a 4.5.2 build made with `--dev`, create `wzm_shot.flag` in the `run` folder, or set `WZM_DIAG_SHOT` to one or more frame numbers. The game writes `shot_<n>.bmp` files there.
