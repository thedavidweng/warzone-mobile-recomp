# Repository Guidelines

- Standards baseline: `thedavidweng/home` (`docs/standards.md`).
- Never commit proprietary game files: `.apk`, `.apks`, `.apkm`, `.so`, `.ff`, `.xpak`, `.shard`, `.profdata`, or generated C outputs (`gen/`).
- Keep `recompiler/` and `runtime/` version-agnostic. Put game-version-specific addresses, patches, and Lua scripts under `targets/<version>/`.
- Keep all scripts free of personal/machine-specific absolute paths; accept paths via CLI arguments or environment variables.
- Put large translation, build, and CDN artifacts outside the repository worktree.

## Gate & Testing

- Run `mise run gate` before every push (`hk.pkl` enforces this on `pre-push`).
- Integration tests (no proprietary game files required): `python3 -m unittest discover -s tests/integration -p 'test_*.py' -v` or `pytest`.
- Native build from an official APK bundle: `python3 tools/build_wzm.py --apk <bundle> --out <external-dir> --jobs 6`.
- Architecture and troubleshooting docs: `docs/architecture.md` and `docs/runbooks.md`.

## Naming Conventions

- Python modules, functions, and variables use `snake_case`; classes use `PascalCase`; constants use `UPPER_SNAKE_CASE`.
- C runtime functions use `rt_` (runtime), `imp_` (guest import shims), or module prefixes (`mbg_`, `fsr_`, `astc_`) in `snake_case`; target-specific files end with `_<ver>.c` (e.g., `hooks_452.c`, `match_452.c`).
- Integration tests live under `tests/integration/` and follow `test_<module>.py` with `Test*` classes and `test_*` methods.
