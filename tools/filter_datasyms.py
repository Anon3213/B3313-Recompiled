"""Copy vanilla's data symbols without the sections where A2AE put code.

A section is left out when one of A2AE's code sections takes its ROM address at another vram,
which N64Recomp refuses.

Usage: filter_datasyms.py <vanilla datasyms.toml> <a2ae syms.toml> <out datasyms.toml>
"""

import re
import sys
import tomllib
from pathlib import Path


def field(part: str, name: str) -> str | None:
    """The value of the section's line `<name> = <value>`, without quotes, if it has one."""
    found = re.search(rf'(?m)^{name} = "?([^"\n]*)"?$', part)
    return found[1] if found else None


def main() -> None:
    """Write the data symbols with the sections A2AE's code took left out."""
    vanilla, a2ae, out = (Path(arg) for arg in sys.argv[1:4])
    code = {s["rom"]: s["vram"] for s in tomllib.loads(a2ae.read_text())["section"]}
    kept: list[str] = []
    for part in re.split(r"(?m)^(?=\[\[section\]\])", vanilla.read_text()):
        rom, vram = field(part, "rom"), field(part, "vram")
        if rom and vram and int(rom, 16) in code and code[int(rom, 16)] != int(vram, 16):
            print("dropped", field(part, "name"))
            continue
        kept.append(part)
    out.write_text("".join(kept), newline="\n")


if __name__ == "__main__":
    main()
