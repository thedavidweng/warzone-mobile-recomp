# warzone-mobile-recomp

Open-source, version-decoupled static recompiler and cross-platform native runtime for **Call of Duty: Warzone Mobile** (Android ARM64).

> **No proprietary game files are distributed in this repository.** Supply your own legally obtained official `.apk` / `.apks` / `.apkm` / `.xapk` bundle (from your device backup or APK archive).

## Highlights

- **100% open-source pipeline**: Version-agnostic AArch64-to-C static translator (`recompiler/`), cross-platform native runtime (`runtime/`), version-specific target manifests and hooks (`targets/<version>/`), and offline asset tools (`tools/`).
- **Unmodified official APK support**: Auto-detects the game build via SHA-256 and ELF GNU Build-ID (`tools/target_detect.py`). Supports final release **4.5.2.22729281** (primary target, verified end-to-end) and **3.10.0.19854920** (reference target). See [`docs/targets.md`](docs/targets.md).
- **Cross-platform native execution**:
  - **macOS 14.4+ (Apple Silicon / Intel)**: Native Vulkan via MoltenVK + SDL2 + Retina HiDPI swapchain + hardware ASTC on Apple Silicon + automatic Metal3 Argument Buffer bindless SPIR-V rewrite + native `os_sync_wait_on_address` futexes.
  - **Linux (x86_64 / arm64)**: Native Vulkan + SDL2 + ASTC decode.
  - **Windows (x86_64)**: Native Vulkan + Win32 + XInput/KBM via `llvm-mingw` + fixed `do_futex` bitset wake handling.
- **Full 4.5.2 offline gameplay & PC UX**:
  - **CDNi & boot stability**: Local offline CDNi responder and streamed asset cache with reliable cold-boot progression past `state=20` to `state=24(Idle)` and zero Activision server dependency.
  - **Native PC controls**: Foreground 1:1 mouse aim with yaw/pitch clamping, `Esc` pause menu with clean cursor release/recapture, KBM HUD text prompts, and virtual/native gamepad movement support without KBM regression.
  - **All 7 MP maps & Battle Royale**: Play `nuketown`, `crash`, `shipment` (`slaughterhouse`), `hardhat`, `downtown`, `rebirth`, and `verdansk` with single-PID multi-map switching, plus full **Verdansk** (`vanilla`) and **Rebirth Island** (`resurgence`) Battle Royale (fixed squad drops, armed bot starter loadouts, bot death weapon drops, downed protection, and clean BR exit back to the 3D lobby).
  - **Cross-platform Vulkan Overlay & Visuals**: Pure-Vulkan `F10` Interactive Menu (`Graphics`, `Play` / Match Hub, and `LAN` tabs) and `Shift+F12` Performance HUD (FPS, frametime graph, CPU, RSS, swapchain/3D resolution) on macOS, Linux, and Windows; Retina HiDPI support; native-resolution graphics presets (`native60` / `balanced` / `ultra`) and `fsr_upscale=auto` near-native bypass in `wzm_settings.ini` and `F10`; and Console HUD (`hud_style=console`) hiding mobile touch overlays.
  - **Survival Wave Mode & BO6 Buy Station**: Embedded Lua survival director (`wzmSurvival.lua`) with wave progression, scaling, and kill/wave cash rewards, paired with the `[B]` BO6 Buy Station (`wzmShop.lua`) for weapons, equipment, and killstreaks.
  - **4.5.2 LAN Multiplayer**: Host and Client discover and join through the `F10` Overlay LAN tab, then enter the same live 3D match on the Host server over UDP `28960-28999`. Native SystemLink parties, remote `SV_DirectConnect`, shared gamestate/NCS loading, clean leave, and abrupt-Client disconnect survival are verified without a Client-local solo-match fallback (see [`docs/runbooks.md`](docs/runbooks.md#7-452-lan-multiplayer-status-and-diagnostics)).
  - **Performance & Human-like Bots**: MoltenVK `VK_EXT_layer_settings` async Metal queue submission, near-native FSR 1 auto-bypass, computed-goto indirect dispatch, NZCV flag elision/fusion, stack-allocated `_nv`, multi-core `engine_workers` scaling, lock-free `_Thread_local` `rt_emutls`, compact `sl_pool`, tiered `-O3`/`-O2`/`-O0` + optional PGO (`--pgo-gen` / `--pgo-use`), and toggleable Human-like Bots (`[bots] humanlike=1/0`). On Apple M3 at native Retina (`2876x1616`), 3D Lobby runs at `101-115 FPS` and Nuketown TDM (`5:2:2`) runs at `48-58 FPS` (`51.4` med / `52.0` avg with PGO `native60`). See the [4.5.2 Before/After Benchmark](docs/runbooks.md#9-452-beforeafter-performance-benchmark) in `docs/runbooks.md`.

## Repository Layout

- `recompiler/`: Version-agnostic AArch64-to-C static translator (`arm64rec.py`, `elfmodel.py`, `build.py`) and build-time external Lua header generator (`gen_lab_lua.py`).
- `runtime/`: Cross-platform Android/Bionic/POSIX/JNI/Vulkan/SDL2/Audio/ASTC/FSR runtime, INI graphics router (`gfx_settings.c`), pure-Vulkan 2D overlay (`overlay_vk.c`), compact `sl_pool.c`, and UDP LAN transport (`wzmnet.c`).
- `targets/4.5.2/`: Build `4.5.2.22729281` manifest (`target.json`), hook/patch/tier tables (`hooks.txt`, `insn_hooks.txt`, `code_patches.txt`, `known_entries.txt`, `sl_access_sites.txt`, `hot_functions.txt`, `slow_files.txt`), offline bridge (`hooks_452.c`), local match/BR/Survival/LAN/Dvar engine (`match_452.c`), Human-like Bots (`bots_452.c`), and Lua scripts (`lua/wzmSurvival.lua`, `lua/wzmShop.lua`).
- `targets/3.10/`: Build `3.10.0.19854920` reference target manifest, hooks, patches, tiered compile lists (`hot_functions.txt`, `slow_files.txt`), and Lua scripts.
- `tools/`:
  - `build_wzm.py`: Unified cross-platform builder (macOS / Linux / Windows) with tiered `-O2`/`-O0` compilation and optional `--dev` diagnostic builds.
  - `build_452_macos.py`: Incremental macOS arm64 builder for 4.5.2 with tiered `-O2`/`-O0` compilation and `--dev` support.
  - `target_detect.py`: Identifies target version from any APK bundle or `.so`.
  - `decode_cdn.py`: Pure-Python decoder for 3.10 `ENCRYPT_COMPRESS` manifests and 4.5.2 `ECCm` `meta_archive` packages.
  - `cdn_backup.py`: Multi-threaded downloader & SHA-1 verifier for CDNi shards and streamed `*_cdn.xpak` assets.
  - `gen_mod_bridge.py`: Generates cross-module PLT forwarding bridges (`libgame.so` <-> `libc++_shared.so` / `libvmpc.so` / `libeevsdgz.so`).
  - `gen_target_matrix.py`: Regenerates `docs/targets.md` from `targets/*/target.json`.
  - `scrub_log.py`: Redacts local paths, IPs, emails, and tokens from `wzm_log.txt` before sharing.

## Prerequisites

- **macOS** 14.4 or later (`os_sync_wait_on_address` futex support):
  ```sh
  brew install llvm sdl2 molten-vk vulkan-loader pkg-config python
  ```
- **Linux (Debian/Ubuntu)**:
  ```sh
  sudo apt install clang lld llvm libsdl2-dev pkg-config python3 libvulkan-dev
  ```
- **Windows**:
  Install Python 3.10+ and [`llvm-mingw`](https://github.com/mstorsjo/llvm-mingw/releases) (`ucrt-x86_64`), then pass `--toolchain C:\llvm-mingw`.

## Quick Start

### 1. Inspect your APK bundle

```sh
python3 tools/target_detect.py /path/to/warzone_mobile.apkm
```

### 2. (Optional) Back up CDN assets for 100% offline play

Extract `assets/shard/meta_archive` (4.5.2) or `assets/shard/manifest.json` (3.10) from your APK, decode it, and mirror the CDN assets to an external drive (~27 GB for 4.5.2):

```sh
python3 tools/decode_cdn.py /path/to/meta_archive --out meta.decoded --extract-dir ./meta_out
python3 tools/cdn_backup.py --manifest ./meta_out/manifest.json --out /path/to/cdn_backup --jobs 32 --langs all
```

### 3. Recompile and build natively

Place `--out` on a drive with at least ~10 GB free space (outside this git repo). Default builds compile in Release mode (`-DWZM_RELEASE`) with tiered `-O3` hot chunks (plus `-mcpu=native` on Apple Silicon macOS) / `-O1` baseline chunks / `-O0` oversized slow chunks and optional `--pgo-gen` / `--pgo-use`; pass `--dev` to include diagnostic screenshot capture:

```sh
python3 tools/build_wzm.py \
  --apk /path/to/warzone_mobile.apkm \
  --out /path/to/wzm-build \
  --cdn-dir /path/to/cdn_backup \
  --jobs 6
```

### 4. Run

```sh
# macOS / Linux
/path/to/wzm-build/run/launch.sh

# Windows
C:\path\to\wzm-build\run\launch.bat
```

## Controls, Hotkeys & Configuration (4.5.2)

| Input / Trigger | Action |
|---|---|
| `WASD` + Mouse / Gamepad | Native 1:1 PC movement & look (`Alt` frees cursor; keybinds configurable in `wzm_settings.ini`) |
| `Esc` | Close active `F10` overlay (without opening game pause behind it), or toggle in-match Pause menu with cursor release |
| `F10` | Toggle cross-platform **Interactive Vulkan Menu** (`Graphics`, `Play` / Match Hub, and `LAN` tabs) |
| `Shift+F12` | Toggle cross-platform **Vulkan Performance HUD** (FPS, frametime sparkline, CPU %, RSS MB, swapchain & 3D resolution) |
| `B` | Open/close **BO6 Buy Station** in Survival Wave mode (weapons, equipment, killstreaks) |
| `F6` / `F7` / `F8` | Quick-launch offline **Nuketown** / **Crash** / **Shipment** TDM (5 enemy + 2 ally AI bots) |
| `F9` | Toggle **3rd-Person Camera** |
| `F11` | Toggle **Fullscreen** |
| `WZM_AUTO_PLAY=map:mode:enemies:allies:diff` | Auto-launch offline match once main menu reaches `state=24(Idle)` (e.g. `nuketown:tdm:5:2:2`, `verdansk:br:12:1:2`, `nuketown:survival:6:0:1`) |
| `wzm_play.flag` | Write `<map> <mode> <enemies> <allies> <diff>` or `lobby` into run dir to switch matches live |
| `WZM_LAN_ROLE` / `wzm_lan.flag` | Trigger LAN commands (`host`, `scan`, `join <ip>`, `leave`) on UDP `28960-28999`; the same actions are available through the `F10` Overlay LAN tab |

Supported 4.5.2 maps: `nuketown`, `crash`, `shipment` (`slaughterhouse`), `hardhat`, `downtown`, `rebirth`, `verdansk`.
Supported modes: `tdm`, `domination`, `hardpoint`, `kc` (`kill_confirmed`), `sd`, `frontline`, `br` (Verdansk `vanilla` / Rebirth `resurgence`), `survival` (Wave mode + BO6 Shop).
Bot difficulty (`diff`): `0` Recruit, `1` Regular, `2` Hardened, `3` Veteran. Toggle Human-like Bots in `wzm_settings.ini` with `[bots] humanlike=1` (or `0` for unmodified native AI).

## Documentation & Benchmarks

- [`docs/architecture.md`](docs/architecture.md): Pipeline overview, version-agnostic module boundaries, and runtime/target subsystems.
- [`docs/runbooks.md`](docs/runbooks.md): Troubleshooting, tiered builds, honest LAN status, `wzm_settings.ini` tuning, and the [4.5.2 Before/After Performance Benchmark](docs/runbooks.md#9-452-beforeafter-performance-benchmark).
- [`docs/targets.md`](docs/targets.md): Auto-generated matrix of supported target builds and manifest assets.

## Platform Notes

- **Native Vulkan (Windows / Linux)**: Supports `SPV_EXT_descriptor_indexing` unbounded descriptor arrays directly without SPIR-V rewriting.
- **macOS 14.4+ (Apple Silicon / MoltenVK 1.4.x)**: Verified end-to-end on Apple Silicon with zero MoltenVK errors, zero pipeline failures, and zero `VK_ERROR_DEVICE_LOST`:
  - Enables `SDL_WINDOW_ALLOW_HIGHDPI` for Retina 2x swapchains (e.g. `2876x1616` swapchain / `2720x1536` 3D scene), configures MoltenVK via `VK_EXT_layer_settings` (async queue submits, concurrent Metal shader compilation, fast math), and applies preset-based sampler anisotropy (`4x` / `8x` / `16x`).
  - Exposes Apple Silicon Metal Tier 2 Argument Buffer descriptor limits (`maxDescriptorSetSampledImages = 500000`) so the engine builds its full bindless descriptor set layout (`set=1`, 173 bindings).
  - Automatically rewrites top-level descriptor `OpTypeRuntimeArray` declarations to `OpTypeArray[N]` matching the exact `descriptorCount` declared per binding in `vkCreateDescriptorSetLayout` (`137216` for 4.5.2 `b=306`, `208896` for 3.10 `b=294`).
  - Advertises `VK_FORMAT_R8G8B8A8_UNORM` and hardware-blits `RGBA8 -> BGRA8` onto an opaque `CAMetalLayer` created on the AppKit main thread for accurate colors and full-screen compositing.
  - Uses native `os_sync_wait_on_address` futex waits in `runtime/shims_sys.c` for reliable CDNi boot and low-overhead synchronization.

## Legal & Credits

- Static recompiler architecture inspired by and built alongside upstream open-source research from `Warzone-Mobile-Recompiled` and `Pixelgamer4k/WZM-4.5.2-offline-source`.
- All Call of Duty / Warzone Mobile trademarks, binaries, and game assets remain the property of Activision Publishing, Inc.
