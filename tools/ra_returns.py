"""Write N64Recomp instruction patches for the functions that return through a copy of $ra.

Hand-written functions may keep their return address in another register and return through it
(`move $s7, $ra` ... `jr $s7`); each such `jr` is patched into a `jr $ra`.

In recompiled code a call is a C call and `$ra` holds no return address, so a return through a
copy of it jumps to whatever the register held (0 for B3313's func_802DB18C, on every door).
The patches go between two marker lines in the config, replacing what was there.

Usage: ra_returns.py <syms.toml> <rom.z64> <config.toml> <N64Recomp src/symbol_lists.cpp>
"""

import re
import sys
import tomllib
from pathlib import Path

ZERO, RA = 0, 31
BEGIN = "# BEGIN returns through a copy of $ra (tools/ra_returns.py)"
END = "# END returns through a copy of $ra"
# The MIPS opcodes decoded here, by the VR4300 manual's names.
OP_SPECIAL, OP_JAL = 0x00, 0x03
FUNCT_JR = 0x08
# The immediate instructions that write rt: addi, addiu, slti, sltiu, andi, ori, xori, lui, daddi, daddiu.
IMMEDIATE_OPS = {0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0x18, 0x19}
# The loads to a general register, which write rt: lb, lh, lwl, lw, lbu, lhu, lwr, lwu.
LOAD_OPS = range(0x20, 0x28)
# or, addu, daddu: `rd = rs + $zero` copies a register.
COPY_FUNCTS = {0x25, 0x21, 0x2D}


def written_register(instr: int) -> int | None:
    """The general register an instruction writes, for the kinds that matter here."""
    op = instr >> 26
    if op == OP_SPECIAL:
        if instr & 0x3F == FUNCT_JR:  # jr writes nothing
            return None
        return (instr >> 11) & 31
    if op in IMMEDIATE_OPS or op in LOAD_OPS:
        return (instr >> 16) & 31
    if op == OP_JAL:
        return RA
    return None


def skipped_names(symbol_lists: Path) -> set[str]:
    """The functions N64Recomp never translates, which an instruction patch must not name.

    They are its reimplemented and ignored lists.
    """
    text = symbol_lists.read_text()
    found: set[str] = set()
    for list_name in ("reimplemented_funcs", "ignored_funcs"):
        body = text.split(f"N64Recomp::{list_name} {{", 1)[1].split("};", 1)[0]
        found.update(re.findall(r'"([^"]+)"', body))
    return found


def main() -> None:
    """Find the returns through a copy of $ra and write their patches into the config."""
    syms = tomllib.loads(Path(sys.argv[1]).read_text())
    rom = Path(sys.argv[2]).read_bytes()
    skipped = skipped_names(Path(sys.argv[4]))
    patches: list[tuple[str, int, int]] = []
    for section in syms["section"]:
        for func in section.get("functions", []):
            if func["name"] in skipped:
                continue
            copies: set[int] = set()
            for pc in range(func["vram"], func["vram"] + func["size"], 4):
                offset = section["rom"] + pc - section["vram"]
                instr = int.from_bytes(rom[offset : offset + 4], "big")
                op, rs, rt, rd = (
                    instr >> 26,
                    (instr >> 21) & 31,
                    (instr >> 16) & 31,
                    (instr >> 11) & 31,
                )
                if op == OP_SPECIAL and instr & 0x3F == FUNCT_JR and rs in copies:
                    patches.append((func["name"], pc, (instr & ~(31 << 21)) | (RA << 21)))
                    continue
                if op == OP_SPECIAL and instr & 0x3F in COPY_FUNCTS and {rs, rt} == {RA, ZERO} and rd != RA:
                    copies.add(rd)
                    continue
                written = written_register(instr)
                if written is not None:
                    copies.discard(written)
    lines = [BEGIN]
    for name, pc, value in patches:
        lines += [
            "[[patches.instruction]]",
            f'func = "{name}"',
            f"vram = 0x{pc:08X}",
            f"value = 0x{value:08X}",
        ]
        print(f"{name}: jr at 0x{pc:08X}")
    lines.append(END)
    config = Path(sys.argv[3])
    text = config.read_text()
    if BEGIN in text:
        before, rest = text.split(BEGIN, 1)
        text = before + "\n".join(lines) + rest.split(END, 1)[1]
    else:
        text = text.rstrip("\n") + "\n\n" + "\n".join(lines) + "\n"
    config.write_text(text, newline="\n")


if __name__ == "__main__":
    main()
