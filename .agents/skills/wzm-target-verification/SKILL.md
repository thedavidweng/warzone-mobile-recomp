---
name: wzm-target-verification
description: Verify APK bundles, target.json manifests, generated target docs, and repo gate checks in warzone-mobile-recomp without leaking proprietary files.
---

# WZM Target Verification

Use this skill when inspecting a Warzone Mobile APK/APKM bundle, editing `targets/<version>/`, or preparing changes for `warzone-mobile-recomp`.

## Workflow

1. Identify a bundle externally without copying proprietary files into the repo:
   ```sh
   python3 tools/target_detect.py /path/to/warzone_bundle.apkm
   ```
2. Keep `recompiler/` and `runtime/` version-agnostic; put version-specific offsets, hooks, and patches exclusively under `targets/<version>/`.
3. Regenerate `docs/targets.md` after editing any `targets/*/target.json`, hook table, or Lua directory:
   ```sh
   python3 tools/gen_target_matrix.py
   ```
4. Scrub any `wzm_log.txt` excerpt before sharing in issues or PRs:
   ```sh
   python3 tools/scrub_log.py /path/to/wzm_log.txt
   ```
5. Run the full repository gate before pushing:
   ```sh
   mise run gate
   ```
