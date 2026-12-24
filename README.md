# warzone-mobile-recomp

Open-source, version-decoupled static recompiler and cross-platform native runtime for **Call of Duty: Warzone Mobile** (Android ARM64).

> **No proprietary game files are distributed in this repository.** Supply your own legally obtained official `.apk` / `.apks` / `.apkm` / `.xapk` bundle (from your device backup or APK archive).

## Highlights

- **100% open-source pipeline**: AArch64-to-C static translator (`recompiler/`), cross-platform runtime (`runtime/`), version-specific target definitions (`targets/<version>/`), and offline asset tools (`tools/`).
- **Unmodified official APK support**: Auto-detects the game build via SHA-256 / ELF GNU Build-ID (`tools/target_detect.py`). Supports final release **4.5.2.22729281** (primary target, verified end-to-end) and **3.10.0.19854920** (reference target).
- **Cross-platform native execution**:
  - **macOS (Apple Silicon / Intel)**: Native Vulkan via MoltenVK + SDL2 + hardware ASTC on Apple Silicon + automatic Metal3 Argument Buffer bindless SPIR-V compatibility.
  - **Linux (x86_64 / arm64)**: Native Vulkan + SDL2 + ASTC decode.
  - **Windows (x86_64)**: Native Vulkan + Win32 + XInput/KBM via `llvm-mingw`.
- **Full 4.5.2 offline gameplay & PC UX**:
  - Local offline CDNi responder & streamed asset cache (zero Activision server dependency).
  - Offline fence skip, local profile stats binding, 3-layer unlock-all (weapons, attachments, camos, operators, skins, perks, streaks, equipment), and starter loadout seeding.
  - Local match hosting (Nuketown, Crash, Shipment, Hardhat, Downtown, Rebirth, Verdansk) with loopback packet routing, Demonware `bdNet` LAN mode, and native AI bot spawning.
  - Native PC keyboard/mouse & gamepad support, live graphics Dvar controls (Native resolution preset, uncapped FPS, SMAA, CAS, 16x Aniso), 3rd-person camera toggle, and quick-launch hotkeys.

## Repository Layout

- `recompiler/`: Version-agnostic AArch64-to-C static translator (`arm64rec.py`, `elfmodel.py`, `build.py`).
- `runtime/`: Cross-platform Android/Bionic/POSIX/JNI/Vulkan/SDL2/Audio/ASTC/FSR runtime.
- `targets/4.5.2/`: Build `4.5.2.22729281` manifest (`target.json`), hooks (`hooks.txt`, `insn_hooks.txt`, `known_entries.txt`), offline bridge (`hooks_452.c`), and local match/bot/graphics engine (`match_452.c`).
- `targets/3.10/`: Build `3.10.0.19854920` reference target manifest, hooks, patches, and Lua scripts.
- `tools/`:
  - `build_wzm.py`: Unified cross-platform builder (macOS / Linux / Windows) accepting any `.apkm`/`.apks`/`.apk`.
  - `target_detect.py`: Identifies target version from any APK bundle or `.so`.
  - `decode_cdn.py`: Pure-Python decoder for 3.10 `ENCRYPT_COMPRESS` manifests and 4.5.2 `ECCm` `meta_archive` packages.
  - `cdn_backup.py`: Multi-threaded downloader & SHA-1 verifier for CDNi shards and streamed `*_cdn.xpak` assets.
  - `gen_mod_bridge.py`: Generates cross-module PLT forwarding bridges (`libgame.so` ↔ `libc++_shared.so` / `libvmpc.so` / `libeevsdgz.so`).

## Prerequisites

- **macOS** 14.4 or later:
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

Place `--out` on a drive with at least ~10 GB free space (outside this git repo):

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

## Controls & Hotkeys (4.5.2)

| Input / Trigger | Action |
|---|---|
| `WASD` + Mouse / Gamepad | Native PC movement & look (configurable in `wzm_settings.ini`) |
| `F6` | Quick-launch offline **Nuketown TDM** (5 enemy + 2 ally AI bots) |
| `F7` | Quick-launch offline **Crash TDM** |
| `F8` | Quick-launch offline **Shipment TDM** |
| `F9` | Toggle **3rd-Person Camera** |
| `F10` | Open **Advanced Graphics** settings |
| `F11` | Toggle **Fullscreen** |
| `Shift+F12` | Toggle **Performance Overlay** (Windows) |
| `WZM_AUTO_PLAY=map:mode:enemies:allies:diff` | Auto-launch offline match once main menu loads (e.g. `nuketown:tdm:5:2:2`) |
| `wzm_play.flag` | Write `<map> <mode> <enemies> <allies> <diff>` into run dir to launch live |

Supported 4.5.2 maps: `nuketown`, `crash`, `shipment` (`slaughterhouse`), `hardhat`, `downtown`, `rebirth`, `verdansk`.
Supported modes: `tdm`, `domination`, `hardpoint`, `kc` (`kill_confirmed`), `sd`, `frontline`.
Bot difficulty (`diff`): `0` Recruit, `1` Regular, `2` Hardened, `3` Veteran.

## Platform Notes

- **Native Vulkan (Windows / Linux)**: Supports `SPV_EXT_descriptor_indexing` unbounded descriptor arrays directly without SPIR-V rewriting.
- **macOS (Apple Silicon / MoltenVK 1.4.x)**: Verified end-to-end on Apple M3 with zero MoltenVK errors, zero pipeline failures, and zero `VK_ERROR_DEVICE_LOST`:
  - Exposes Apple Silicon Metal Tier 2 Argument Buffer descriptor limits (`maxDescriptorSetSampledImages = 500000`) so the engine builds its full bindless descriptor set layout (`set=1`, 173 bindings).
  - Automatically rewrites top-level descriptor `OpTypeRuntimeArray` declarations to `OpTypeArray[N]` matching the exact `descriptorCount` declared per binding in `vkCreateDescriptorSetLayout` (`137216` for 4.5.2 `b=306`, `208896` for 3.10 `b=294`).
  - Advertises `VK_FORMAT_R8G8B8A8_UNORM` and hardware-blits `RGBA8 -> BGRA8` onto an opaque `CAMetalLayer` created on the AppKit main thread for accurate colors and full-screen compositing.
- **4.5.2 Native AI Bots**: Spawns native AI bots (`SV_AddBot` + `SV_DirectConnect` + `sendGame` + `enterWorld` + team assignment + difficulty scaling) for full offline TDM/objective matches (default 5 enemies + 2 allies).

## Legal & Credits

- Static recompiler architecture inspired by and built alongside upstream open-source research from `Warzone-Mobile-Recompiled` and `Pixelgamer4k/WZM-4.5.2-offline-source`.
- All Call of Duty® / Warzone™ Mobile trademarks, binaries, and game assets remain the property of Activision Publishing, Inc.
