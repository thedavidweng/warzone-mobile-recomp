#!/usr/bin/env python3
"""Generate C import-forwarding thunks for cross-module symbols across all translated ELFs."""

import argparse
import os
import re
import sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(REPO, "recompiler"))
import elfmodel


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--imports-table", action="append", required=True, help="path(s) to *imports_table.c")
    ap.add_argument("--mod", action="append", default=[], metavar="LIB.so:N", help="translated ELF module (0=main, 1..N=extra)")
    ap.add_argument("--runtime-dir", default=os.path.join(REPO, "runtime"))
    ap.add_argument("--out", required=True, help="output C file path")
    a = ap.parse_args()

    # Collect all imp_* functions already implemented in runtime/*.c
    defined = set()
    for fn in os.listdir(a.runtime_dir):
        if not fn.endswith(".c"):
            continue
        txt = open(os.path.join(a.runtime_dir, fn), errors="ignore").read()
        for m in re.finditer(r"\bvoid\s+(imp_[A-Za-z0-9_$]+)\s*\(", txt):
            defined.add(m.group(1))
        for m in re.finditer(r"\bM[12]F?\(\s*([A-Za-z0-9_]+)\s*\)", txt):
            defined.add("imp_" + m.group(1))

    # Collect exports from all translated modules
    exports = {}  # sym_name -> (mod_id, soname, rva)
    for spec in a.mod:
        path, n_s = spec.rsplit(":", 1)
        n = int(n_s)
        soname = os.path.basename(path)
        e = elfmodel.Elf(path)
        for s in e.dynsyms():
            if s["shndx"] != 0 and s["name"] and s["value"]:
                exports.setdefault(s["name"], (n, soname, s["value"]))

    # Collect unique imp_* referenced by all imports_table.c files
    seen = set()
    needed = []
    for tbl_path in a.imports_table:
        if not os.path.exists(tbl_path):
            continue
        tbl = open(tbl_path, errors="ignore").read()
        for m in re.finditer(r'\{\s*"([^"]+)"\s*,\s*(imp_[A-Za-z0-9_$]+)\s*\}', tbl):
            sym, cfn = m.group(1), m.group(2)
            if cfn not in defined and cfn not in seen:
                seen.add(cfn)
                needed.append((sym, cfn))

    lines = [
        "/* Auto-generated cross-module PLT import bridge. */",
        '#include "rt.h"',
        "#include <stdio.h>",
        "uint64_t rt_load_extra(Ctx *c, const char *soname);",
        "",
    ]
    forwarded = 0
    stubbed = 0
    for sym, cfn in needed:
        if sym in exports:
            mod_id, soname, rva = exports[sym]
            if mod_id == 0:
                lines.append(f"__attribute__((weak)) void {cfn}(Ctx *c) {{ rt_call(c, rt_img_base + 0x{rva:x}ull); }}")
            else:
                lines.append(
                    f'__attribute__((weak)) void {cfn}(Ctx *c) {{ if (!rt_mod_base[{mod_id}]) rt_load_extra(c, "{soname}"); '
                    f"rt_call(c, rt_mod_base[{mod_id}] + 0x{rva:x}ull); }}"
                )
            forwarded += 1
        else:
            lines.append(
                f'__attribute__((weak)) void {cfn}(Ctx *c) {{ static int once; if (!once) {{ once = 1; '
                f'fprintf(stderr, "[bridge] unimplemented import {sym}\\n"); }} c->x[0] = 0; }}'
            )
            stubbed += 1

    os.makedirs(os.path.dirname(os.path.abspath(a.out)), exist_ok=True)
    with open(a.out, "w") as f:
        f.write("\n".join(lines) + "\n")
    print(f"[bridge] generated {a.out}: {forwarded} cross-module forwards, {stubbed} fallback stubs", flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
