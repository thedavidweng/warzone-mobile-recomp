## Summary

<!-- Briefly describe what this PR changes and why. -->

## Target / Area

- [ ] `recompiler/` (version-agnostic AArch64 translator)
- [ ] `runtime/` (version-agnostic native runtime)
- [ ] `targets/<version>/` (version-specific hooks, patches, or match logic)
- [ ] `tools/` (build, detection, CDN archival, or bridge scripts)
- [ ] Docs / CI / repo config

## Verification

- [ ] Ran `pytest` / `python3 -m unittest discover -s tests/integration -p "test_*.py" -v`
- [ ] Verified no proprietary game files (`.apk`/`.apks`/`.apkm`/`.so`/`.ff`/`.xpak`/`.shard`) or machine-specific paths are included
