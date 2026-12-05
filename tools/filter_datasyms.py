"""Copies vanilla's data symbols without the sections whose ROM address one of A2AE's code
sections takes at another vram, which N64Recomp refuses (A2AE put code where those were).

Usage: filter_datasyms.py <vanilla datasyms.toml> <a2ae syms.toml> <out datasyms.toml>
"""

import re
import sys
import tomllib
from pathlib import Path

code = {s["rom"]: s["vram"] for s in tomllib.loads(Path(sys.argv[2]).read_text())["section"]}
text = Path(sys.argv[1]).read_text()
parts = re.split(r"(?m)^(?=\[\[section\]\])", text)
kept = []
for part in parts:
    rom = re.search(r"(?m)^rom = (0x[0-9A-Fa-f]+)", part)
    vram = re.search(r"(?m)^vram = (0x[0-9A-Fa-f]+)", part)
    if rom and vram and int(rom[1], 16) in code and code[int(rom[1], 16)] != int(vram[1], 16):
        print("dropped", re.search(r'(?m)^name = "(.*)"', part)[1])
        continue
    kept.append(part)
Path(sys.argv[3]).write_text("".join(kept), newline="\n")
