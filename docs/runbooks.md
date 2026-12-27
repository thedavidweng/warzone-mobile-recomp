# Troubleshooting Runbooks & Benchmarks

Operational checks, build tuning, LAN diagnostics, and reproducible benchmark procedures for `warzone-mobile-recomp`.

## 1. `target_detect.py` Build-ID or SHA-256 Mismatch

1. Run `python3 tools/target_detect.py /path/to/bundle.apkm` to print the detected `libgame.so` GNU Build-ID and SHA-256.
2. Compare against `targets/<version>/target.json` (summarized in `docs/targets.md`).
3. If the APK is a modded or re-signed split bundle, ensure the unmodified `split_config.arm64_v8a.apk` containing the original `libgame.so` (or `liblab.clean.so`) is present.

## 2. MoltenVK Bindless Limits or `VK_ERROR_DEVICE_LOST` (macOS)

1. Confirm macOS 14.4+ and Homebrew dependencies are installed (`brew list --versions molten-vk vulkan-loader sdl2`).
2. Inspect `wzm_log.txt` in the external run directory for `vkCreateDescriptorSetLayout` or `OpTypeRuntimeArray` rewrite errors.
3. Verify Apple Silicon Metal Tier 2 Argument Buffer limits are active in `runtime/shims_vulkan.c` (`maxDescriptorSetSampledImages = 500000`) and that `launch.sh` exports `MVK_CONFIG_USE_METAL_ARGUMENT_BUFFERS=1`.

## 3. Offline CDNi Cache and Boot Stability

1. Validate manifest decoding directly with `python3 tools/decode_cdn.py --help` and the integration suite (`mise run test`).
2. Confirm mirrored shards and `*_cdn.xpak` files are stored in the external run directory, never inside this repository worktree.
3. On macOS 14.4+, `runtime/shims_sys.c` uses `os_sync_wait_on_address` for guest futexes so cold boots progress cleanly past `state=20(FinalizeFileSystemDB)` to `state=24(Idle)`. Normal 4.5.2 boots emit 2-3 benign recovered Android protector lines (`faulted (SIGSEGV ...) -> recovering`, `[loaddiag] ... ABORTED`, `[drm] ... aborted its call`); exclude those when checking logs for real crashes.

## 4. FPS Telemetry, Overlay & Diagnostic Screenshots

1. The runtime log prints `[perf] <fps> fps (...)` every 5 seconds once frames are presented.
2. Press `Shift+F12` in any build (macOS, Linux, Windows) to toggle the pure-Vulkan Performance HUD, and `F10` to open the Interactive Menu (`Graphics`, `Play`, `LAN`).
3. Build with `--dev` (`tools/build_wzm.py` or `tools/build_452_macos.py`) to omit `-DWZM_RELEASE` and compile in development tools; default Release builds omit them.
4. In a 4.5.2 `--dev` build, create `wzm_shot.flag` in the run directory, or set `WZM_DIAG_SHOT=<LUI frame>[,<frame>...]`, to write `shot_<n>.bmp` there.

## 5. Runtime Crash or Hook Triage

1. Collect the tail of `wzm_log.txt` from the external run directory and scrub personal paths, IPs, emails, and tokens with `python3 tools/scrub_log.py /path/to/wzm_log.txt` before sharing (never commit `wzm_log.txt` or proprietary dumps).
2. Cross-reference crashing guest addresses against `targets/<version>/hooks.txt` and `targets/<version>/insn_hooks.txt`, and for 4.5.2 against `targets/4.5.2/symbols_452.h`.
3. Run `mise run gate` before pushing any fix to verify repo hygiene, workflow security, lint rules, target matrix sync, and integration tests.

## 6. Tiered `-O3`/`-O0` Compilation, PGO & Incremental Builds

Both `tools/build_wzm.py` and `tools/build_452_macos.py` read `hot_functions.txt` and `slow_files.txt` from the active target directory (configured in `targets/<ver>/target.json` or resolved by default filename):

1. **Protector VM (`m1_rec_*.c`)**: Always compiled at `-O2` for sibling tail-call optimization.
2. **Slow / oversized chunks (`-O0`)**: Any `rec_*.c` defining a function listed in `slow_files.txt` (or any generated C file `>= 3.5 MB`) compiles directly at `-O0`, skipping clang optimization timeouts and multi-GB memory spikes. `slow_files.txt` takes precedence over `hot_functions.txt`.
3. **Hot chunks (`-O3`, plus `-mcpu=native` on Apple Silicon macOS)**: Any `rec_*.c` defining (not merely prototyping) a function listed in `hot_functions.txt` compiles at `-O3` (with `-mcpu=native` on Apple Silicon macOS).
4. **Baseline chunks (`-O1`)**: All remaining translated chunks compile at `-O1` by default (override in `tools/build_wzm.py` with `--opt`, e.g. `--opt O2`).
5. **Per-object `.opt` sidecar & PGO subdirectories**: Each translated `.o` stores its compiled optimization flag in `<obj>.opt`, and PGO builds use separate object subdirectories (`pgo-gen`, `pgo-use-<sha256>`), so tier or profile changes recompile only affected chunks.
6. **Optional Profile-Guided Optimization (`--pgo-gen` / `--pgo-use`)**:
   - Build an instrumented binary with `--pgo-gen` (compiles with `-fprofile-instr-generate -DWZM_PGO_GEN`, flushing profiles periodically on all platforms).
   - Run a 2-3 minute representative session (3D Lobby + Nuketown TDM) with `LLVM_PROFILE_FILE=/path/to/wzm_%p.profraw`, merge via `llvm-profdata merge -o /path/to/wzm.profdata /path/to/wzm_*.profraw`, then rebuild with `--pgo-use /path/to/wzm.profdata`.

## 7. 4.5.2 LAN Multiplayer Status and Diagnostics

### Current Status (Honest Scope)

- **Implemented and verified**:
  - All 5 4.5.2 LAN hooks (`0x3b66f1c`, `0x1623de0`, `0x16140c8`, `0x3ba1708`, `0x3f244bc`) and 2 partystate code patches (`targets/4.5.2/code_patches.txt`).
  - Version-agnostic POSIX `getifaddrs` (`runtime/shims_io.c`) and UDP `28960-28999` transport (`runtime/wzmnet.c`, `bdNet` game port remapping).
  - Native SystemLink lobby hosting (`PartyHost_StartLobby`), encrypted DemonWare `bdDTLS` negotiation, genuine `PartyJoin` state 9 (`members=2`), and the native OOB handshake (`getchallenge` / `connect` / `connectResponse` / `strt_cmd` / `strt_resp`).
  - Host `SV_PacketEvent` (`0x3cf0998`) drains remote router packets into `SV_PacketDispatch`; `SV_DirectConnect` allocates the remote client and the Host records remote `clientEnterWorld`. The Client advances through the real connection state machine and sends `class_select`; it never calls the local match queue to imitate LAN play.
  - LAN Client level loading is synchronous through `0x3abaf4c`, with the loader returned to idle through `0x3abb0d8(0)`. The retained `global_stream_cfwd` NCS asset (`0x1730230` + `0x367bde0`) produces exact Host/Client checksum parity. The instruction hook at `0x15db3dc` rejects redundant party-start requests after the remote route is established.
  - The complete Overlay flow (`HOST` -> `SCAN` / `JOIN` -> Host `Play` / `LAUNCH MATCH` -> Client `LEAVE`) enters the same live Nuketown TDM match. In final-source validation, Host remained rendering for 35 seconds after both clean leave (`32.1 fps`) and abrupt Client `SIGTERM` (`56.8 fps`), with no fatal/crash lines.
- **Validation orchestration**:
  - On the 16 GB dual-instance test machine, pause Client before Host level loading and resume it when Host accepts `strt_resp`; this avoids simultaneous peak level-load memory and late join after Host class selection. It does not replace any LAN or Overlay action.
  - Restrict the solo party bot request to non-LAN matches. Submitting the seven-bot solo request on a two-member LAN Host was the root cause of Host rendering dropping to 0 FPS.

### Diagnostic Commands

- Trigger roles via environment (`WZM_LAN_ROLE=host|client`, optional `WZM_LAN_PORT`, `WZM_LAN_HOST`), `wzm_lan.flag` (`host 28960`, `scan`, `join 127.0.0.1`, `leave`), or the `F10` Overlay `LAN` tab.
- Confirm sockets remain strictly inside UDP `28960-28999`:
  ```sh
  lsof -nP -iUDP:28960-28999
  ```

## 8. `wzm_settings.ini` Tuning & Human-like Bots

Settings live in `wzm_settings.ini` inside the external run directory and can be edited live through the `F10` Overlay `Graphics` tab or directly on disk:

```ini
[graphics]
preset=balanced       ; native60 | balanced | ultra (or WZM_GFX_PRESET env override)
render_scale=100
fps_limit=0
fov=90
anisotropy=8          ; preset default: native60=4, balanced=8, ultra=16 (explicit value overrides)
upscaler=fsr1
fsr_upscale=auto      ; auto (skip at >=95% / <=1.10x native) | 0 (off) | 1 (force on)
vsync=1

[game]
hud_style=console

[bots]
humanlike=1
```

- Set `[graphics] preset` (`native60`, `balanced` default, or `ultra`) to tune native-resolution rendering quality without downscaling. `balanced` keeps SMAA and shadows on at 8x anisotropy; `native60` trims heavy post-processing (SSR, depth-of-field, bloom, half-res shadows, 4x anisotropy) while keeping full native Retina resolution; `ultra` enables all 19 Ultra Dvars at 16x anisotropy. Explicit `[dvars]` entries always override preset defaults. Both `GRAPHICS PRESET` and `FSR 1 UPSCALE` are also adjustable in the `F10` Overlay `Graphics` tab.
- Set `[graphics] fsr_upscale=auto` (default) to bypass the 2-pass `RGBA16F` FSR 1 compute shader when rendering at native resolution (`render_scale >= 95` or `0`, or swapchain/game ratio `<= 1.10x`), eliminating unnecessary compute overhead while keeping FSR 1 active for scaled modes.
- Set `[bots] humanlike=1` to enable the 4.5.2 Human-like Bots layer (strafing, burst firing, smoothed aim, active movement across TDM and BR), or `humanlike=0` to restore unmodified native AI bot behavior.
- Set `[game] hud_style=console` (default) to hide mobile touch controls in-match, or `mobile` to restore them.

## 9. 4.5.2 Before/After Performance Benchmark

This benchmark compares the pre-M5 baseline (M4-end build) against the post-M5 optimized build (`engine_workers`, lock-free `_Thread_local` `rt_emutls`, Windows `do_futex` bitset fix, compact `sl_pool`, tiered `-O2`/`-O0` compilation, and Human-like Bots) on identical hardware and `wzm_settings.ini`.

### Reproducible Measurement Protocol

1. **Build in Release mode (no `--dev`)**:
   ```sh
   python3 tools/build_452_macos.py \
     --translated /path/to/wzm-work/release_452/translated \
     --bins /path/to/wzm-work/release_452/bins \
     --out /path/to/wzm-work/release_452/build \
     --jobs 6
   ```
2. **Pin identical `wzm_settings.ini`** in the external run directory (`vsync=0`, `fps_limit=120`, `render_scale=100`, `fov=90`, `anisotropy=16`, `hud_style=console`, `[bots] humanlike=1` for post-M5 bot verification).
3. **3D Frontend Lobby measurement (>= 45s)**:
   - Launch `/path/to/wzm-work/release_452/run/launch.sh > /tmp/wzm_bench_lobby.log 2>&1` with the window in the foreground.
   - Wait for `state=24(Idle)` plus 10 seconds warm-up, then collect at least 45 seconds (>= 9 samples) of periodic `[perf] <fps> fps` lines.
   - Stop cleanly with `kill -TERM <pid>` and verify `pgrep -x wzm` is empty.
4. **Foreground Nuketown TDM measurement (>= 45s)**:
   - Launch with `WZM_AUTO_PLAY=nuketown:tdm:5:2:2` in the foreground (bring window to front so macOS does not throttle background spaces).
   - After `clientEnterWorld!`, wait 20 seconds for warm-up, then collect at least 45 seconds (>= 9 samples) of `[perf]` lines during active combat.
   - Stop cleanly with `kill -TERM <pid>` and verify `pgrep -x wzm` is empty.
5. **Summarize `[perf]` samples**:
   ```sh
   python3 -c '
   import re, statistics, sys
   vals = [float(m.group(1)) for m in re.finditer(r"\[perf\]\s+([0-9]+(?:\.[0-9]+)?)\s+fps", open(sys.argv[1]).read())]
   print(f"n={len(vals)} median={statistics.median(vals):.2f} avg={statistics.mean(vals):.2f} min={min(vals):.2f} max={max(vals):.2f}")
   ' /tmp/wzm_bench_tdm.log
   ```

### Recorded Results (4.5.2.22729281)

- **Host**: Apple M3 (8-core CPU, 10-core GPU, 16 GB RAM, macOS 27.2, MoltenVK 1.4.x, SDL2 2.32.x), back-to-back A/B under identical host load
- **Settings**: Identical `wzm_settings.ini` (`vsync=0`, `fps_limit=120`, `render_scale=100`, `anisotropy=16`, `hud_style=console`; post-M5 with `[perf] engine_workers=4` default and `[bots] humanlike=1`)
- **Pre-M5 baseline commit**: `81165b9` (M4-end Release build prior to M5 optimizations)
- **Post-M5 optimized branch**: `feat/wzm-452-m5-perf-bots-docs` (M5 tiered Release build: 91 hot `-O2`, 26 slow `-O0`, 1009 baseline `-O1`, 77 m1 `-O2`; 4 extra engine workers `40..43`, `_Thread_local` `rt_emutls`, compact `sl_pool` with 22 verified SL text access sites, Human-like Bots)

| Scenario | Metric | Pre-M5 Baseline (`81165b9`) | Post-M5 Optimized (M5 tiered Release) | Delta |
| --- | --- | --- | --- | --- |
| Cold Boot | Time to `state=24(Idle)` / 3D Lobby live | `48.3 s` / `73.4 s` | `36.1 s` / `50.2 s` | `-25.3%` / `-31.6%` |
| 3D Frontend Lobby (>= 50s steady-state) | Samples (`n`) | `10` | `11` | - |
| 3D Frontend Lobby (>= 50s steady-state) | Median / Avg FPS | `18.25` / `18.72` | `20.60` / `22.37` | `+12.9%` / `+19.5%` |
| 3D Frontend Lobby (>= 50s steady-state) | Avg / Worst Frame Time (ms) | `53.87` / `300` | `47.13` / `440` | `-12.5%` avg |
| Foreground Nuketown TDM (`5:2:2`, `n=11` post-`map is up`) | Samples (`n`) | `11` | `11` | - |
| Foreground Nuketown TDM (`5:2:2`, `n=11` post-`map is up`) | Median / Avg FPS | `6.40` / `5.82` | `6.80` / `6.53` | `+6.3%` / `+12.2%` |
| Foreground Nuketown TDM (`5:2:2`, `n=11` post-`map is up`) | Avg / Worst Frame Time (ms) | `198.09` / `5121` | `155.42` / `3059` | `-21.5%` / `-40.3%` |
| Foreground Nuketown TDM (`5:2:2`, `n=11` post-`map is up`) | Engine Worker Threads (`ps -M`) | `54-55` (2 engine workers) | `59-61` (+4 extra workers `40..43`, default active `4`) | `+5-6` threads |

### Native Retina 60 FPS Optimization Progression (4.5.2.22729281, Apple M3)

Measured on the same Apple M3 (8-core CPU, 10-core GPU, 16 GB RAM, fanless, macOS 27.2, MoltenVK 1.4.2, warm `pipeline_cache.psob`) at true native Retina resolution (`2876x1616` swapchain / `2720x1536` 3D scene, `vsync=0`, `fps_limit=120`, `render_scale=100`, `[bots] humanlike=1`):

- **Slice 1 (MoltenVK & Vulkan runtime)**: Replaced runtime `setenv("MVK_CONFIG_*")` (which MoltenVK ignores because `NSProcessInfo` is snapshotted at launch) with `VK_EXT_layer_settings` (`MVK_CONFIG_SYNCHRONOUS_QUEUE_SUBMITS=0`, `MVK_CONFIG_SHOULD_MAXIMIZE_CONCURRENT_COMPILATION=1`, `MVK_CONFIG_FAST_MATH_ENABLED=1`, `MVK_CONFIG_USE_METAL_ARGUMENT_BUFFERS=1`, `MVK_CONFIG_VK_SEMAPHORE_SUPPORT_STYLE=1`, `MVK_CONFIG_PREFILL_METAL_COMMAND_BUFFERS=0`, `MVK_CONFIG_TEXTURE_1D_AS_2D=1`), added `fsr_upscale=auto` near-native bypass, and fixed `rt_pcache_report` for `pipeline_cache.psob`. Render-thread `vkQueueSubmit` blocking samples dropped from `544` to `2` (`-99.6%`) and pipeline build time dropped from `243.6 s` to `48.5-87.0 s`.
- **Slice 2 (Native-resolution presets)**: Added `[graphics] preset` (`native60` / `balanced` / `ultra`) and `F10` Graphics tab controls.
- **Slice 3 (Recompiler codegen + `-O3 -mcpu=native` + PGO)**: Added computed-goto indirect dispatch, NZCV flag elision/fusion, stack-allocated `_nv` scratchpad, `-O3` hot / `-O1` baseline tiered compilation (with `-mcpu=native` on Apple Silicon macOS), and macOS/Linux PGO profile flushing (`--pgo-gen` / `--pgo-use`).

| Stage / Configuration (Native Retina `100%`) | 3D Lobby FPS (med / avg / max) | Nuketown TDM `5:2:2` FPS (med / avg / max) | TDM Frame Avg / Worst (ms) | TDM CPU % | Pipeline Build (`pl_secs`) |
| --- | --- | --- | --- | --- | --- |
| **Slice 0 Baseline** (`679e3cd`, Ultra, FSR1 ON) | `30.3-39.6` steady | `25.9-27.3` steady (30s shader stall earlier) | `36.4-39.5` / `13062` | `299-316%` | `243.6 s` |
| **Slice 1** (MoltenVK layer settings + FSR1 auto-bypass, Ultra) | `105.9-118.6` | `27.0-30.6` steady (zero 30s freeze) | `32.7-37.2` / `2329` | `314%` | `51.4 s` |
| **Slice 2** (`preset=balanced`, pre-codegen) | `~105` | `41.50` / `41.43` / `50.00` | `24.6` / `366` | `350%` | `62.7 s` |
| **Slice 3** (codegen + `-O3`, `preset=ultra`) | `109.50` / `107.50` / `112.10` | `48.60` / `46.21` / `52.10` | `22.2` / `1458` | `245%` | `87.0 s` |
| **Slice 3** (codegen + `-O3`, `preset=balanced`) | `102.25` / `102.07` / `104.30` | `46.70` / `47.43` / `56.70` | `21.7` / `1525` | `229%` | `48.5 s` |
| **Slice 3** (codegen + `-O3`, `preset=native60`) | `113.50` / `112.80` / `115.20` | `50.80` / `49.54` / `57.80` | `20.8` / `1867` | `261%` | `85.4 s` |
| **Slice 3 + PGO** (`--pgo-use`, `preset=native60`) | `101.80` / `101.02` / `103.00` | **`51.40` / `52.00` / `57.60`** | **`19.4` / `195`** | `284%` | `61.1 s` |
| **Slice 3 + PGO** (`--pgo-use`, `preset=ultra`) | `101.70` / `101.64` / `103.90` | `46.90` / `45.36` / `50.60` | `22.6` / `1595` | `231%` | `87.0 s` |
| **Slice 3 Verdansk BR** (`20:0:1`, `preset=balanced`) | - | `32.40` / `30.20` / `38.00` | `38.1` / `2784` | `218%` | `83.4 s` |

Note: At `render_scale=75%` with `preset=ultra` (Slice 3), Nuketown TDM measures `42.80 med / 45.51 avg / 53.90 max FPS` (`22.4 ms`), nearly identical to `100%` (`48.60 med / 46.21 avg / 52.10 max FPS`). This confirms that after Slice 1-3, Nuketown TDM at native Retina resolution is CPU-bound in translated C (primarily engine task workers and the LuaJIT VM interpreter), leaving `~2-3 ms/frame` of CPU headroom to close for locked 60 FPS in TDM.

## 10. Symbol Table (4.5.2)

`targets/4.5.2/symbols_452.h` is the only place that names image offsets. The target C files use the names, and a test rejects a raw literal for any address already in the table.

- Add a name once you have observed what the address does; leave it as a raw literal otherwise.
- Before adding an `FN_` entry, check that the address is listed in the generated `functable.c`. A mid-function address is a `SITE_`.

To label the binary in Ghidra, import `libgame.so` with image base `0` (import dialog, Options), export the table, and run the bundled `ImportSymbolsScript.py` on the result:

```sh
sed -nE -e 's/^#define (FN_[^ ]+) +(0x[0-9a-f]+)ull.*/\1 \2 f/p' \
  -e 's/^#define ((SITE|G|GOT)_[^ ]+) +(0x[0-9a-f]+)ull.*/\1 \3 l/p' \
  targets/4.5.2/symbols_452.h > /tmp/symbols_452.txt
```
