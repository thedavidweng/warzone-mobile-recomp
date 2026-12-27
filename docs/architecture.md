# Architecture

`warzone-mobile-recomp` separates version-agnostic static translation and native runtime execution from game-version-specific addresses, hooks, patches, and Lua scripts.

## Pipeline Overview

```mermaid
flowchart LR
    APK[Official APK / APKM] --> TD[tools/target_detect.py]
    TD --> TJ[targets/<ver>/target.json]
    APK --> BW[tools/build_wzm.py]
    TJ --> BW
    BW --> REC[recompiler/arm64rec.py]
    BW --> LUA[recompiler/gen_lab_lua.py]
    REC --> GENC[Generated C Chunks]
    LUA --> LUAG[External lua_gen/*.h]
    GENC --> BR[tools/gen_mod_bridge.py]
    TIERS[hot_functions / slow_files] --> CC[Tiered clang -O2/-O1/-O0]
    RT[runtime/ Native Shims] --> CC
    BR --> CC
    LUAG --> CC
    TG[targets/<ver>/*.c] --> CC
    CC --> BIN[Native Executable]
    CDN[Offline CDNi Cache] --> BIN
```

## Module Boundaries

`mise run check-hygiene` enforces a strict boundary: `recompiler/` and `runtime/` must never reference `targets/4.5.2`, `targets/3.10`, `hooks_452`, or `match_452`. All version-specific behavior connects to `runtime/` strictly through weak target callbacks declared in `runtime/rt.h` (`rt_target_hotkey`, `rt_target_boot_status`, `rt_target_request_resize`, `rt_target_fps_apply`, `rt_target_texture_quality_path`, `rt_target_on_gfx_setting_changed`, `rt_target_overlay_action`, `rt_target_overlay_status`).

### `recompiler/` (Version-Agnostic Translation & Lua Embedding)

- `elfmodel.py` & `arm64rec.py`: AArch64 ELF loader and static AArch64-to-C translator supporting multi-module builds (`libgame.so` plus protector/VM/C++ helper `.so` modules), hook tables (`--hooks`, `--insn-hooks`), known entry seeds (`--known-entries`), emulated TLS lowering (`--emutls-fn`), and compact string-list pool rewriting (`--sl-sites`).
- `gen_lab_lua.py`: Build-time Lua-to-C-header embedder that reads `targets/<ver>/lua/` and writes generated headers strictly to an external build directory (`<out>/lua_gen/`), preserving file mtimes when inputs are unchanged so incremental builds stay fast.
- `build.py`: Reference 3.10 build orchestrator.

### `runtime/` (Cross-Platform Native Execution)

- **Core & Synchronization (`rt.c`, `shims_sys.c`, `shims_pthread.c`, `sl_pool.c`)**:
  - Lock-free `_Thread_local` `rt_emutls` fast path for guest emulated TLS lookups.
  - Version-agnostic multi-core `engine_workers` helper allowing targets to register verified worker descriptors without placing guest addresses in `runtime/`.
  - Compact `sl_pool.c` string-list backing store for translated `--sl-sites` accesses.
  - Native macOS 14.4+ `os_sync_wait_on_address` futex implementation and Windows `do_futex` bitset wake handling in `shims_sys.c`.
- **Graphics, Windowing & Pure-Vulkan Overlay (`shims_vulkan.c`, `shims_window.c`, `shims_window_sdl.inc`, `gfx_settings.c`, `overlay_vk.c`, `astc_decode.cpp`, `fsr4.c`)**:
  - Retina HiDPI swapchain support (`SDL_WINDOW_ALLOW_HIGHDPI`), 16x default sampler anisotropy, dynamic render scale, FSR/CAS upscaling, and MoltenVK Metal3 Argument Buffer `OpTypeRuntimeArray` rewriting.
  - Version-agnostic `gfx_settings.c` validating and persisting `wzm_settings.ini` keys and routing live changes to target callbacks.
  - Self-contained cross-platform pure-Vulkan 2D overlay (`overlay_vk.c`) composited directly before `vkQueuePresentKHR`: provides the `Shift+F12` Performance HUD (FPS, frametime sparkline, CPU %, RSS MB, swapchain/3D resolution) and `F10` Interactive Menu (`Graphics`, `Play` / Match Hub, and `LAN` tabs) with clean `Esc` and cursor-grab ownership.
- **Networking & Shims (`wzmnet.c`, `shims_io.c`, `jni.c`, `shims_audio.c`)**:
  - UDP `28960-28999` LAN transport and discovery (`wzmnet.c`) plus POSIX `getifaddrs` (`shims_io.c`) so DemonWare `bdNet` resolves local addresses cleanly on macOS and Linux.

### `targets/<version>/` (Version-Pinned Manifests, Hooks & Gameplay)

- **`targets/4.5.2/`** (Primary verified target, `4.5.2.22729281`):
  - Manifest & tables: `target.json`, `hooks.txt`, `insn_hooks.txt`, `code_patches.txt`, `known_entries.txt`, `sl_access_sites.txt`, `hot_functions.txt`, `slow_files.txt`.
  - `symbols_452.h`: Named functions, globals and GOT slots of `libgame.so`, shared by the C hooks and reverse-engineering tools.
  - `hooks_452.c`: Offline CDNi stability, fence skip, profile/unlock-all bridge, worker registration, and hook dispatch.
  - `bots_452.c`: Toggleable Human-like Bots (`[bots] humanlike=1/0`) hooking `Bot_BuildUserCmd` (`0x265d564`) with smoothed aim, strafe, tactical sprint, and ADS/burst combat behavior across MP and BR.
  - `match_452.c`: Foreground 1:1 mouse aim & KBM prompts, virtual/native gamepad movement hook, all 7 MP maps with single-PID multi-map switching, Verdansk (`vanilla`) & Rebirth (`resurgence`) Battle Royale (bot squad drops, starter guns, death weapon drops, downed protection, clean lobby teardown), 19 INI-driven graphics Dvars + Console HUD, Survival wave director + BO6 Buy Station grant handler, and native SystemLink LAN hooks (5 LAN hooks, 2 partystate patches, `PartyJoin`, `SV_DirectConnect`), remote router-packet dispatch into the Host server, synchronous Client level/NCS synchronization, and shared-match clean/abrupt disconnect handling without a Client-local solo-match fallback.
  - `lua/`: `wzmSurvival.lua` (wave HUD and cash progression) and `wzmShop.lua` (`[B]` BO6 Buy Station UI), communicating with `match_452.c` through newline-delimited LUI result directives (`set:`, `surv:`, `lan:`, `log:`).
- **`targets/3.10/`** (Reference target, `3.10.0.19854920`): Reference manifest, hook/patch tables, `hot_functions.txt`, `slow_files.txt`, `sl_access_sites.txt`, and Lua scripts.

### `tools/` (CLI Utilities & Tiered Builders)

- `build_wzm.py` & `build_452_macos.py`: Cross-platform and macOS arm64 incremental builders supporting Release (`-DWZM_RELEASE`, default) and `--dev` builds, external Lua header generation, cross-module bridge generation, and tiered translated-C compilation (`-O2` for `hot_functions.txt` and protector `m1_rec_*` chunks, `-O0` for `slow_files.txt` and `>= 3.5 MB` chunks, baseline `-O1`/`--opt` for all other chunks) with per-object `.opt` sidecar cache invalidation.
- `target_detect.py`, `decode_cdn.py`, `cdn_backup.py`, `gen_mod_bridge.py`, `gen_target_matrix.py`, `scrub_log.py`: Bundle detection, offline CDN decoding/mirroring, PLT bridge generation, target matrix doc generation, and log redaction.
