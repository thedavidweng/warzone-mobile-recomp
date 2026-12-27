"""The 4.5.2 symbol table stays the single source of named addresses."""

import re
import unittest
from pathlib import Path

TARGET = Path(__file__).resolve().parents[2] / "targets" / "4.5.2"
SYMBOL_RE = re.compile(r"^#define ((?:FN|SITE|G|GOT)_\w+) +0x([0-9a-f]+)ull\b", re.M)
COMMENT_OR_STRING_RE = re.compile(r'/\*.*?\*/|//[^\n]*|"(?:\\.|[^"\\\n])*"', re.S)


class TestSymbolTable(unittest.TestCase):
    def setUp(self):
        header = (TARGET / "symbols_452.h").read_text(encoding="utf-8")
        self.symbols = SYMBOL_RE.findall(header)
        self.assertEqual(len(self.symbols), header.count("#define "), "malformed symbol line")

    def test_names_and_addresses_are_unique(self):
        for column in zip(*self.symbols, strict=True):
            self.assertEqual(len(column), len(set(column)))

    def test_sources_use_names_for_known_addresses(self):
        names = {int(addr, 16): name for name, addr in self.symbols}
        for src in sorted(TARGET.glob("*.c")):
            code = COMMENT_OR_STRING_RE.sub("", src.read_text(encoding="utf-8"))
            for literal in re.findall(r"\b0x([0-9a-fA-F]{6,8})(?:u|ull)?\b", code):
                self.assertNotIn(int(literal, 16), names, f"{src.name}: use {names.get(int(literal, 16))}")


if __name__ == "__main__":
    unittest.main()
