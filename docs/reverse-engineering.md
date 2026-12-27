# Reverse engineering

The game is translated, not decompiled. To change its behavior we still need to know what some of its functions do, and we collect that knowledge here.

## Symbol table

[`targets/4.5.2/symbols_452.h`](../targets/4.5.2/symbols_452.h) names the parts of `libgame.so` that have been identified. The names are ours, not the game's original symbols.

| Prefix | Meaning |
| --- | --- |
| `FN_` | Start of a function |
| `SITE_` | An instruction inside a function, used for hooks and patches |
| `G_` | A global variable |
| `GOT_` | An entry in the global offset table |

The C files for the target use these names. A test rejects a raw address in them if the table already has a name for it.

When you add an entry:

- Name an address only after you have seen what it does. Otherwise leave it as a number.
- Before you add an `FN_` entry, check that the address is in the generated `functable.c`. If it is not, it is in the middle of a function and should be a `SITE_`.

## Label the binary in Ghidra

1. Import `libgame.so` with image base `0` (in the import dialog, under **Options**).
2. Convert the table:

   ```sh
   sed -nE -e 's/^#define (FN_[^ ]+) +(0x[0-9a-f]+)ull.*/\1 \2 f/p' \
     -e 's/^#define ((SITE|G|GOT)_[^ ]+) +(0x[0-9a-f]+)ull.*/\1 \3 l/p' \
     targets/4.5.2/symbols_452.h > /tmp/symbols_452.txt
   ```

3. Run Ghidra's `ImportSymbolsScript.py` and choose that file.

The conversion is tested, the import into Ghidra is not.

## Supporting another game version

Addresses change with every release, so each version has its own folder in `targets/`. A new one needs at least a `target.json` with the library's Build-ID and SHA-256, its hook and patch tables, and a list of known entry points. Use `targets/4.5.2/` as the model, and run `python3 tools/gen_target_matrix.py` to update the [list of builds](targets.md).

Nothing about a version belongs in `recompiler/` or `runtime/`. See [Architecture](architecture.md).
