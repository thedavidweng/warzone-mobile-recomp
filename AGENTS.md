# Repository Guidelines

- Never commit proprietary game files: `.apk`, `.apks`, `.apkm`, `.so`, `.ff`, `.xpak`, `.shard`, `.profdata`, or generated C outputs (`gen/`).
- Keep `recompiler/` and `runtime/` version-agnostic. Put game-version-specific addresses, patches, and Lua scripts under `targets/<version>/`.
- Keep all scripts free of personal/machine-specific absolute paths; accept paths via CLI arguments or environment variables.
- Put large translation, build, and CDN artifacts outside the repository worktree.
