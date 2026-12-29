# Architecture

The project turns the Android game's machine code into C and compiles it together with a replacement for the Android system. Three parts are kept separate:

- `recompiler/` translates code. It knows ARM64, not this game.
- `runtime/` stands in for Android: libc, threads, files, JNI, windows, input, sound and Vulkan. It works with any supported game version.
- `targets/<version>/` holds everything tied to one release: addresses, hooks, patches, and new features written in C and Lua.

## From APK to program

```mermaid
flowchart LR
    APK["Official APK"] --> TD["target_detect.py<br>finds the version"]
    TD --> REC["arm64rec.py<br>translates ARM64 to C"]
    TG["targets/4.5.2<br>hooks, patches, lists"] --> REC
    REC --> GEN["Generated C"]
    GEN --> CC["clang"]
    RT["runtime/"] --> CC
    TG --> CC
    CC --> BIN["Native program"]
    CDN["Local game content"] --> BIN
```

`tools/build_wzm.py` runs all of this. The generated C is written to the output folder and is never committed, because it is derived from the game.

Each guest function becomes one C function that works on a structure with the ARM registers. Calls from the game into Android libraries go to functions in `runtime/` instead. A hook replaces or wraps a guest function with C code from the target folder.

The game ships several libraries that call each other: `libgame.so`, the C++ standard library and two that belong to its copy protection. `tools/gen_mod_bridge.py` generates the code that connects them.

## Boundaries between the parts

`recompiler/` and `runtime/` must not name a game version's files. `mise run check-hygiene` rejects references to `targets/4.5.2`, `targets/3.10`, `hooks_452` and `match_452` there.

When the runtime needs something from the target, it calls a weak function declared in `runtime/rt.h`. The target implements the ones it needs:

| Callback | Called for |
| --- | --- |
| `rt_target_hotkey` | A key press, for example `F6` |
| `rt_target_boot_status` | Startup progress |
| `rt_target_request_resize` | A window size change |
| `rt_target_fps_apply` | A new frame rate limit |
| `rt_target_texture_quality_path` | Choosing a texture quality |
| `rt_target_on_gfx_setting_changed` | A changed graphics setting |
| `rt_target_overlay_action`, `rt_target_overlay_status` | Buttons and status text in the `F10` menu |

## `recompiler/`

| File | Purpose |
| --- | --- |
| `elfmodel.py` | Loads ARM64 ELF libraries |
| `arm64rec.py` | Translates them to C. Takes hook tables (`--hooks`, `--insn-hooks`), extra entry points (`--known-entries`), known jump targets (`--br-targets`), the thread-local storage function (`--emutls-fn`) and string pool accesses to rewrite (`--sl-sites`) |
| `gen_lab_lua.py` | Turns the target's Lua files into C headers in the output folder. Unchanged headers keep their timestamps, so they do not trigger a rebuild |
| `build.py` | Older build script for 3.10 |

## `runtime/`

| Area | Files | Notes |
| --- | --- | --- |
| Core | `rt.c`, `main.c`, `sl_pool.c` | Registers, calls, startup. `rt_emutls` gives the game thread-local storage without locks. `sl_pool.c` is a compact replacement for the engine's script string pool |
| System calls and threads | `shims_sys.c`, `shims_pthread.c`, `shims_proc.c` | Futexes use `os_sync_wait_on_address` on macOS. A helper lets a target start extra engine worker threads |
| Files and network | `shims_io.c`, `cdn_agg.h`, `wzmnet.c` | The local content server, missing-file downloads, and [LAN traffic](lan.md) |
| Android | `jni.c`, `jni_table.c`, `shims_android.c` | The Java side of the app |
| Window and input | `shims_window.c`, `shims_window_sdl.inc` | Win32 on Windows, SDL2 on macOS and Linux. Mouse and keyboard act as a virtual controller |
| Graphics | `shims_vulkan.c`, `pso_async.c`, `astc_decode.cpp`, `fsr/`, `fsr4.c` | Sits between the game and the Vulkan driver: swapchain, render scale, upscaling, ASTC decoding where the GPU lacks it |
| Settings and overlay | `settings.c`, `gfx_settings.c`, `overlay_vk.c` | `wzm_settings.ini`, and the `F10` menu and performance display, drawn just before `vkQueuePresentKHR` |
| Sound | `shims_audio.c` | |

### Vulkan on macOS

MoltenVK needs help with four things:

- **Descriptor limits.** The engine picks its fully bindless layout only if the limits are high enough, so the runtime reports those of Metal Tier 2 argument buffers (`maxDescriptorSetSampledImages = 500000`).
- **Unbounded arrays.** Each descriptor `OpTypeRuntimeArray` in the shaders is rewritten to an `OpTypeArray` with the size the game declared in `vkCreateDescriptorSetLayout`. That is `137216` for binding 306 in 4.5.2 and `208896` for binding 294 in 3.10. Windows and Linux use unbounded arrays directly.
- **Color format.** The swapchain offers `VK_FORMAT_R8G8B8A8_UNORM` and copies it to `BGRA8` on an opaque `CAMetalLayer`, which has to be created on the main thread.
- **Pipeline creation.** MoltenVK compiles shaders while it holds the lock of the pipeline cache, so the game's worker threads and the frame wait for each other. `pso_async.c` compiles with separate caches and merges them. If the frame itself needs a new pipeline that tests or writes depth, its draws are left out until a background thread has built it. Other pipelines, such as full-screen passes, still make the frame wait, because their result may be used in later frames.

## `targets/4.5.2/`

| File | Purpose |
| --- | --- |
| `target.json` | Version, Build-ID, hash, and the names of the files below |
| `hooks.txt`, `insn_hooks.txt` | Functions and single instructions to hook |
| `code_patches.txt` | Small changes to the machine code |
| `known_entries.txt` | Function starts the translator cannot find by itself |
| `br_targets.txt` | Where the indirect jumps of a function can go, if the translator cannot tell. Used for the Lua interpreter |
| `sl_access_sites.txt` | Code that reads the string pool |
| `hot_functions.txt`, `slow_files.txt` | [Optimization levels](building.md#optimization-levels) |
| `symbols_452.h` | [Symbol table](reverse-engineering.md) |
| `hooks_452.c` | Offline startup, profile and unlocks, hook dispatch |
| `match_452.c` | Matches, maps, battle royale, Survival, LAN, mouse aim, graphics settings |
| `bots_452.c` | Human-like bots, through a hook on `Bot_BuildUserCmd` |
| `assets_452.c` | Faster lookups for two steps the game repeats for every asset it loads |
| `lua/` | Survival and buy station screens. They send commands such as `set:`, `surv:`, `lan:` and `log:` to `match_452.c`, one per line |

`targets/3.10/` has the same kind of tables and its own Lua files. It is kept as a reference.

## `tools/`

| Script | Purpose |
| --- | --- |
| `build_wzm.py` | The build, on every platform |
| `build_452_macos.py` | Faster rebuilds of a translated 4.5.2 tree on Apple Silicon |
| `target_detect.py` | Identifies an APK or library |
| `decode_cdn.py`, `cdn_backup.py` | [Save the game content](building.md#game-content) |
| `gen_mod_bridge.py` | Calls between the game's libraries |
| `gen_target_matrix.py` | Generates [targets.md](targets.md) |
| `scrub_log.py` | Removes private data from logs |
