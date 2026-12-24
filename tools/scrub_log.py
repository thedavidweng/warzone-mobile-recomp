#!/usr/bin/env python3
"""Scrub personal paths, IPs, emails, and tokens from wzm_log.txt before sharing publicly."""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

_RULES: list[tuple[re.Pattern[str], str]] = [
    (re.compile(r"/Users/[^/\s\"']+"), "/Users/<user>"),
    (re.compile(r"/home/[^/\s\"']+"), "/home/<user>"),
    (re.compile(r"[A-Za-z]:\\Users\\[^\\\s\"']+"), r"C:\\Users\\<user>"),
    (re.compile(r"\b[A-Za-z0-9._%+-]+@[A-Za-z0-9.-]+\.[A-Za-z]{2,}\b"), "<redacted-email>"),
    (re.compile(r"\b(?:\d{1,3}\.){3}\d{1,3}\b"), "<redacted-ip>"),
    (
        re.compile(r"(?i)\b(bearer|token|authorization|apikey|api_key|secret)([=:\s]+)[^\s\"',;]+"),
        r"\1\2<redacted>",
    ),
]


def scrub_text(text: str) -> str:
    """Return text with local paths, emails, IPv4 addresses, and secret tokens redacted."""
    out = text
    for pattern, repl in _RULES:
        out = pattern.sub(repl, out)
    return out


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("input", nargs="?", help="Path to log file (reads stdin if omitted)")
    ap.add_argument("-o", "--output", help="Write scrubbed output to file (prints to stdout if omitted)")
    args = ap.parse_args(argv)

    raw = Path(args.input).read_text(encoding="utf-8", errors="replace") if args.input else sys.stdin.read()
    scrubbed = scrub_text(raw)

    if args.output:
        Path(args.output).write_text(scrubbed, encoding="utf-8")
    else:
        sys.stdout.write(scrubbed)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
