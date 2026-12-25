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
2. Cross-reference crashing guest addresses against `targets/<version>/hooks.txt` and `targets/<version>/insn_hooks.txt`.
3. Run `mise run gate` before pushing any fix to verify repo hygiene, workflow security, lint rules, target matrix sync, and integration tests.

## 6. Tiered `-O2`/`-O0` Compilation & Incremental Builds

Both `tools/build_wzm.py` and `tools/build_452_macos.py` read `hot_functions.txt` and `slow_files.txt` from the active target directory (configured in `targets/<ver>/target.json` or resolved by default filename):

1. **Protector VM (`m1_rec_*.c`)**: Always compiled at `-O2` for sibling tail-call optimization.
2. **Slow / oversized chunks (`-O0`)**: Any `rec_*.c` defining a function listed in `slow_files.txt` (or any generated C file `>= 3.5 MB`) compiles directly at `-O0`, skipping clang optimization timeouts and multi-GB memory spikes. `slow_files.txt` takes precedence over `hot_functions.txt`.
3. **Hot chunks (`-O2`)**: Any `rec_*.c` defining (not merely prototyping) a function listed in `hot_functions.txt` compiles at `-O2`.
4. **Baseline chunks (`-O1` / `--opt`)**: All remaining chunks compile at the baseline optimization flag (`-O1` by default).
5. **Per-object `.opt` sidecar cache**: Each translated `.o` stores its compiled optimization flag in `<obj>.opt`, so adding or removing entries in `hot_functions.txt` or `slow_files.txt` recompiles only the chunks whose tier changed.

## 7. 4.5.2 LAN Multiplayer Status and Diagnostics

### Current Status (Honest Scope)

- **Implemented and verified**:
  - All 5 4.5.2 LAN hooks (`0x3b66f1c`, `0x1623de0`, `0x16140c8`, `0x3ba1708`, `0x3f244bc`) and 2 partystate code patches (`targets/4.5.2/code_patches.txt`).
  - Version-agnostic POSIX `getifaddrs` (`runtime/shims_io.c`) and UDP `28960-28999` transport (`runtime/wzmnet.c`, `bdNet` game port remapping).
  - Native SystemLink lobby hosting (`PartyHost_StartLobby`), encrypted DemonWare `bdDTLS` negotiation, genuine `PartyJoin` state 9 (`members=2`), native OOB handshake (`getchallenge` / `connect` / `connectResponse` / `strt_cmd` / `strt_resp`), Host `SV_DirectConnect` remote client allocation, and the `F10` Overlay `LAN` tab (`Host`, `Scan`, `Join`, `Leave`) with zero fake solo-match fallback.
- **WIP / Open**:
  - Inbound remote `netchan` server-channel delivery from Client to Host remains open: incoming remote DTLS game-channel datagrams decrypt cleanly on Host, but miss the empty `bdSocketRouter` source table (`0x42cbd80`) and drop at `NetConnection` (`0x3b9f120`) before reaching `SV_ExecuteClientMessage` (`0x3cd4c1c`). Two-human shared-world entry and shared-match disconnect testing depend on completing this server-channel binding.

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
render_scale=100
fps_limit=0
fov=90
anisotropy=16
upscaler=fsr1
vsync=1

[game]
hud_style=console

[bots]
humanlike=1
```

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
2. **Pin identical `wzm_settings.ini`** in the external run directory (`fps_limit=0`, `render_scale=100`, `fov=90`, `anisotropy=16`, `hud_style=console`, `vsync=1`, `[bots] humanlike=1` for post-M5 bot verification).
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

- **Host**: `TBD_BY_M5_FINAL_BENCH` (Apple Silicon macOS 14.4+, MoltenVK 1.4.x, SDL2 2.32.x)
- **Settings**: `wzm_settings.ini` defaults (`render_scale=100`, `fps_limit=0`, `anisotropy=16`, `hud_style=console`)
- **Pre-M5 baseline commit**: `TBD_BY_M5_FINAL_BENCH`
- **Post-M5 optimized commit**: `TBD_BY_M5_FINAL_BENCH`

| Scenario | Metric | Pre-M5 Baseline (`TBD_BY_M5_FINAL_BENCH`) | Post-M5 Optimized (`TBD_BY_M5_FINAL_BENCH`) | Delta |
| --- | --- | --- | --- | --- |
| 3D Frontend Lobby (>= 45s) | Samples (`n`) | `TBD_BY_M5_FINAL_BENCH` | `TBD_BY_M5_FINAL_BENCH` | - |
| 3D Frontend Lobby (>= 45s) | Median / Avg FPS | `TBD_BY_M5_FINAL_BENCH` | `TBD_BY_M5_FINAL_BENCH` | `TBD_BY_M5_FINAL_BENCH` |
| 3D Frontend Lobby (>= 45s) | Avg / Worst Frame Time (ms) | `TBD_BY_M5_FINAL_BENCH` | `TBD_BY_M5_FINAL_BENCH` | `TBD_BY_M5_FINAL_BENCH` |
| Foreground Nuketown TDM (`5:2:2`, >= 45s) | Samples (`n`) | `TBD_BY_M5_FINAL_BENCH` | `TBD_BY_M5_FINAL_BENCH` | - |
| Foreground Nuketown TDM (`5:2:2`, >= 45s) | Median / Avg FPS | `TBD_BY_M5_FINAL_BENCH` | `TBD_BY_M5_FINAL_BENCH` | `TBD_BY_M5_FINAL_BENCH` |
| Foreground Nuketown TDM (`5:2:2`, >= 45s) | Avg / Worst Frame Time (ms) | `TBD_BY_M5_FINAL_BENCH` | `TBD_BY_M5_FINAL_BENCH` | `TBD_BY_M5_FINAL_BENCH` |
| Foreground Nuketown TDM (`5:2:2`, >= 45s) | Engine Worker Threads (`ps -M`) | `TBD_BY_M5_FINAL_BENCH` | `TBD_BY_M5_FINAL_BENCH` | `TBD_BY_M5_FINAL_BENCH` |
