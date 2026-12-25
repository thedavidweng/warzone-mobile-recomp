#!/usr/bin/env python3
"""Generate embedded C Lua headers (bytes + terminating NUL) into an external directory.

Reads Lua source files from --lua-dir and writes generated headers strictly into --out
(preserving each output file's mtime when its generated content is unchanged):
  defaultLua.lua              -> lab_default_lua.h (lab_default_lua)
  wzmGraphics.lua             -> wzm_gfx_lua.h     (wzm_gfx_lua)
  wzmSurvival.lua+wzmShop.lua -> wzm_surv_lua.h    (wzm_surv_lua, wzm_shop_lua)
Missing optional Lua files produce a 0-length NUL-terminated array so any target's
build can include the header cleanly.
"""

import argparse
import os
import sys


def make_array(lua_dir, src_name, var):
    path = os.path.join(lua_dir, src_name)
    src = open(path, "rb").read() if os.path.exists(path) else b""
    data = src + b"\0"
    lines = [
        "  " + ",".join(str(x) for x in data[i : i + 30]) + ","
        for i in range(0, len(data), 30)
    ]
    lines[-1] = lines[-1].rstrip(",")
    body = (
        f"static const unsigned char {var}[] = {{\n"
        + "\n".join(lines)
        + "\n};\n"
        + f"static const unsigned int {var}_len = {len(src)};\n"
    )
    return body, len(src)


def write_header(lua_dir, out_dir, src_name, hdr_name, var, extra=None):
    body, total = make_array(lua_dir, src_name, var)
    for extra_src, extra_var in extra or []:
        b2, n2 = make_array(lua_dir, extra_src, extra_var)
        body += b2
        total += n2
    out = (
        f"/* Auto-generated from {src_name} by recompiler/gen_lab_lua.py. Do not edit by hand. */\n"
        + body
    )
    os.makedirs(out_dir, exist_ok=True)
    dst = os.path.join(out_dir, hdr_name)
    old = open(dst, encoding="utf-8").read() if os.path.exists(dst) else None
    changed = old != out
    if changed:
        with open(dst, "w", encoding="utf-8", newline="\n") as f:
            f.write(out)
    print(f"{hdr_name}: {total} bytes{'' if changed else ' (unchanged)'}")
    return dst


def generate_all(lua_dir, out_dir):
    return [
        write_header(lua_dir, out_dir, "defaultLua.lua", "lab_default_lua.h", "lab_default_lua"),
        write_header(lua_dir, out_dir, "wzmGraphics.lua", "wzm_gfx_lua.h", "wzm_gfx_lua"),
        write_header(
            lua_dir,
            out_dir,
            "wzmSurvival.lua",
            "wzm_surv_lua.h",
            "wzm_surv_lua",
            extra=[("wzmShop.lua", "wzm_shop_lua")],
        ),
    ]


def main(argv=None):
    ap = argparse.ArgumentParser(description="Generate embedded Lua C headers outside the repo worktree.")
    ap.add_argument("--lua-dir", required=True, help="Directory containing target Lua scripts")
    ap.add_argument("--out", required=True, help="External output directory for generated .h files")
    a = ap.parse_args(argv)
    if not os.path.isdir(a.lua_dir):
        raise SystemExit(f"--lua-dir does not exist or is not a directory: {a.lua_dir}")
    generate_all(os.path.abspath(a.lua_dir), os.path.abspath(a.out))
    return 0


if __name__ == "__main__":
    sys.exit(main())
