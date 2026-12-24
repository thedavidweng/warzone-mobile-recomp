"""End-to-end integration tests for recompiler/elfmodel.py and tools/gen_mod_bridge.py."""

import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / "recompiler"))
import elfmodel  # noqa: E402

GEN_MOD_BRIDGE = REPO / "tools" / "gen_mod_bridge.py"


def build_minimal_aarch64_so(exports: list[tuple[str, int]]) -> bytes:
    """Build a minimal valid AArch64 ELF64 shared object with .text, .dynsym, and .dynstr."""
    # Code: add x0, x0, x1; ret
    text_bytes = struct.pack("<II", 0x8B010000, 0xD65F03C0)

    dynstr = bytearray(b"\x00")
    dynsym = bytearray(struct.pack("<IBBHQQ", 0, 0, 0, 0, 0, 0))  # STN_UNDEF
    for name, addr in exports:
        name_off = len(dynstr)
        dynstr.extend(name.encode("ascii") + b"\x00")
        # STB_GLOBAL (1) << 4 | STT_FUNC (2) = 0x12, shndx = 1 (.text)
        dynsym.extend(struct.pack("<IBBHQQ", name_off, 0x12, 0, 1, addr, 8))

    shstrtab = bytearray(b"\x00")
    sec_name_offs = {}
    for sname in (".text", ".dynstr", ".dynsym", ".shstrtab"):
        sec_name_offs[sname] = len(shstrtab)
        shstrtab.extend(sname.encode("ascii") + b"\x00")

    ehdr_size = 64
    phdr_size = 56
    text_off = 0x100
    text_va = 0x1000
    dynstr_off = 0x140
    dynsym_off = 0x180
    shstr_off = dynsym_off + len(dynsym)
    shoff = (shstr_off + len(shstrtab) + 7) & ~7

    buf = bytearray(shoff + 5 * 64)

    e_ident = b"\x7fELF" + bytes([2, 1, 1]) + b"\x00" * 9
    buf[0:16] = e_ident
    struct.pack_into(
        "<HHIQQQIHHHHHH",
        buf,
        16,
        3,          # ET_DYN
        183,        # EM_AARCH64
        1,          # EV_CURRENT
        0,          # e_entry
        ehdr_size,  # e_phoff
        shoff,      # e_shoff
        0,          # e_flags
        ehdr_size,  # e_ehsize
        phdr_size,  # e_phentsize
        1,          # e_phnum
        64,         # e_shentsize
        5,          # e_shnum
        4,          # e_shstrndx (.shstrtab)
    )

    # PT_LOAD covering .text
    struct.pack_into(
        "<IIQQQQQQ",
        buf,
        ehdr_size,
        1,                # PT_LOAD
        5,                # PF_R | PF_X
        text_off,         # p_offset
        text_va,          # p_vaddr
        text_va,          # p_paddr
        len(text_bytes),  # p_filesz
        len(text_bytes),  # p_memsz
        0x1000,           # p_align
    )

    buf[text_off : text_off + len(text_bytes)] = text_bytes
    buf[dynstr_off : dynstr_off + len(dynstr)] = dynstr
    buf[dynsym_off : dynsym_off + len(dynsym)] = dynsym
    buf[shstr_off : shstr_off + len(shstrtab)] = shstrtab

    sections = [
        (0, 0, 0, 0, 0, 0, 0, 0, 0, 0),  # SHT_NULL
        (sec_name_offs[".text"], 1, 6, text_va, text_off, len(text_bytes), 0, 0, 4, 0),
        (sec_name_offs[".dynstr"], 3, 2, 0, dynstr_off, len(dynstr), 0, 0, 1, 0),
        (sec_name_offs[".dynsym"], 11, 2, 0, dynsym_off, len(dynsym), 2, 1, 8, 24),
        (sec_name_offs[".shstrtab"], 3, 0, 0, shstr_off, len(shstrtab), 0, 0, 1, 0),
    ]
    for idx, sec in enumerate(sections):
        struct.pack_into("<IIQQQQIIQQ", buf, shoff + idx * 64, *sec)

    return bytes(buf)


class TestElfAndModBridgePipeline(unittest.TestCase):
    def test_elfmodel_and_gen_mod_bridge_end_to_end(self):
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            main_so = tmp_path / "libgame.so"
            extra_so = tmp_path / "libvmpc.so"
            main_so.write_bytes(build_minimal_aarch64_so([("game_export_fn", 0x1000)]))
            extra_so.write_bytes(build_minimal_aarch64_so([("vmpc_helper_fn", 0x1004)]))

            # Verify elfmodel loads the synthetic AArch64 ELF and reads .text via VA
            e = elfmodel.Elf(str(main_so))
            self.assertEqual(e.text, (0x1000, 0x1008))
            self.assertEqual(struct.unpack("<II", e.read(0x1000, 8)), (0x8B010000, 0xD65F03C0))
            sym_names = [s["name"] for s in e.dynsyms() if s["name"]]
            self.assertEqual(sym_names, ["game_export_fn"])

            # Create an imports_table.c mixing:
            # 1) a real runtime-implemented symbol (imp_malloc in runtime/shims_libc.c)
            # 2) a main-module export (game_export_fn)
            # 3) an extra-module export (vmpc_helper_fn)
            # 4) an unresolved symbol (missing_ext_fn)
            imports_tbl = tmp_path / "imports_table.c"
            imports_tbl.write_text(
                'static const ImportEntry tbl[] = {\n'
                '  { "malloc", imp_malloc },\n'
                '  { "game_export_fn", imp_game_export_fn },\n'
                '  { "vmpc_helper_fn", imp_vmpc_helper_fn },\n'
                '  { "missing_ext_fn", imp_missing_ext_fn },\n'
                '};\n',
                encoding="utf-8",
            )
            out_c = tmp_path / "mod_bridge.c"

            cp = subprocess.run(
                [
                    sys.executable,
                    str(GEN_MOD_BRIDGE),
                    "--imports-table",
                    str(imports_tbl),
                    "--mod",
                    f"{main_so}:0",
                    "--mod",
                    f"{extra_so}:2",
                    "--runtime-dir",
                    str(REPO / "runtime"),
                    "--out",
                    str(out_c),
                ],
                capture_output=True,
                text=True,
                check=True,
            )
            self.assertIn("2 cross-module forwards, 1 fallback stubs", cp.stdout)

            generated = out_c.read_text(encoding="utf-8")
            self.assertNotIn("void imp_malloc(", generated)
            self.assertIn("void imp_game_export_fn(Ctx *c) { rt_call(c, rt_img_base + 0x1000ull); }", generated)
            self.assertIn(
                'void imp_vmpc_helper_fn(Ctx *c) { if (!rt_mod_base[2]) rt_load_extra(c, "libvmpc.so"); '
                "rt_call(c, rt_mod_base[2] + 0x1004ull); }",
                generated,
            )
            self.assertIn('unimplemented import missing_ext_fn', generated)


if __name__ == "__main__":
    unittest.main()
