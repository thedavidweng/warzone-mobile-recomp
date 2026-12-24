# Troubleshooting Runbooks

Operational checks for common build, Vulkan, and offline runtime failures in `warzone-mobile-recomp`.

## 1. `target_detect.py` Build-ID or SHA-256 Mismatch

1. Run `python3 tools/target_detect.py /path/to/bundle.apkm` to print the detected `libgame.so` GNU Build-ID and SHA-256.
2. Compare against `targets/<version>/target.json`.
3. If the APK is a modded or re-signed split bundle, ensure the unmodified `split_config.arm64_v8a.apk` containing the original `libgame.so` is present.

## 2. MoltenVK Bindless Limits or `VK_ERROR_DEVICE_LOST` (macOS)

1. Confirm MoltenVK 1.4+ and Vulkan loader are installed (`brew list --versions molten-vk vulkan-loader sdl2`).
2. Inspect `wzm_log.txt` in the external run directory for `vkCreateDescriptorSetLayout` or `OpTypeRuntimeArray` rewrite errors.
3. Verify Apple Silicon Metal Tier 2 Argument Buffer limits are active in `runtime/shims_vulkan.c` (`maxDescriptorSetSampledImages = 500000`).

## 3. Offline CDNi Cache and Manifest Decoding

1. Validate manifest decoding directly with `python3 tools/decode_cdn.py --help` and the integration suite (`mise run test`).
2. Confirm mirrored shards and `*_cdn.xpak` files are stored in the external run directory, never inside this repository worktree.

## 4. FPS Log and Diagnostic Screenshots

1. The runtime log prints `[perf] <fps> fps (...)` every 5 seconds once frames are presented (on Windows the live console prints it).
2. Build with `--dev` (`tools/build_wzm.py` or `tools/build_452_macos.py`) to compile in the development tools; release builds omit them.
3. In a 4.5.2 `--dev` build, create `wzm_shot.flag` in the run directory, or set `WZM_DIAG_SHOT=<LUI frame>[,<frame>...]`, to write `shot_<n>.bmp` there.

## 5. Runtime Crash or Hook Triage

1. Collect the tail of `wzm_log.txt` from the external run directory and scrub personal paths/IPs/tokens with `python3 tools/scrub_log.py /path/to/wzm_log.txt` before sharing (never commit `wzm_log.txt` or proprietary dumps).
2. Cross-reference crashing guest addresses against `targets/<version>/hooks.txt` and `targets/<version>/insn_hooks.txt`.
3. Run `mise run gate` before pushing any fix to verify repo hygiene, workflow security, lint rules, and integration tests.
