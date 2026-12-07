"""Write N64Recomp instruction patches for the functions that return for their caller.

A hand-written function that took no stack frame may leave by a branch into the function that called it, whose own
end then returns for both: B3313's func_80560D2C, when Mario is far off, branches to func_80560C28's end. On the
console that is one return. Recompiled, a branch into another function is that code called and returned from, so the
caller went on after its call and ran its end a second time, on a frame already given back: every register it
restored was another's, and the game stopped a few objects later (area 5 of levels 7 and 24, and now and then
wherever that object is).

Each such call is patched into a jump, and the callee's own returns into jumps to the instruction after the call,
which tools/find_funcs.py makes a function (`returns_for_callers`): every piece is then left by a tail call, and the
caller's end runs once. That needs the callee called from one place only, which is checked.

The patches go between two marker lines in the config, replacing what was there.

Usage: caller_returns.py <syms.toml> <rom.z64> <config.toml>
"""

import sys
import tomllib
from dataclasses import dataclass
from pathlib import Path
from typing import Any

BEGIN = "# BEGIN returns for the caller (tools/caller_returns.py)"
END = "# END returns for the caller"
# The MIPS opcodes decoded here, by the VR4300 manual's names.
OP_SPECIAL, OP_REGIMM, OP_J, OP_JAL, OP_COP1 = 0x00, 0x01, 0x02, 0x03, 0x11
JR_RA = 0x03E00008
# beq, bne, blez, bgtz and their likely forms.
BRANCH_OPS = {0x04, 0x05, 0x06, 0x07, 0x14, 0x15, 0x16, 0x17}
# bltz, bgez, their likely forms, and the four that link.
REGIMM_BRANCHES = {0x00, 0x01, 0x02, 0x03, 0x10, 0x11, 0x12, 0x13}
COP1_BC = 0x08
# Call delay slot and all: where a call comes back to.
AFTER_CALL = 8


@dataclass(frozen=True)
class Function:
    """A function of the symbols file, and where its code is in the ROM."""

    name: str
    start: int
    end: int
    rom: int

    def words(self, rom: bytes) -> list[tuple[int, int]]:
        """Each instruction's address and word."""
        code = rom[self.rom : self.rom + self.end - self.start]
        return [(self.start + at, int.from_bytes(code[at : at + 4], "big")) for at in range(0, len(code), 4)]


def jump_target(pc: int, instr: int) -> int:
    """Where a `j` or `jal` at `pc` goes."""
    return (pc & 0xF0000000) | ((instr & 0x03FFFFFF) << 2)


def branch_target(pc: int, instr: int) -> int | None:
    """Where the branch at `pc` goes, if `instr` is one."""
    op, rs, rt = instr >> 26, (instr >> 21) & 31, (instr >> 16) & 31
    if op in BRANCH_OPS or (op == OP_REGIMM and rt in REGIMM_BRANCHES) or (op == OP_COP1 and rs == COP1_BC):
        offset = instr & 0xFFFF
        return pc + 4 + 4 * (offset - 0x10000 if offset & 0x8000 else offset)
    return None


def jump_to(target: int) -> int:
    """The `j` to `target`."""
    return (OP_J << 26) | ((target >> 2) & 0x03FFFFFF)


def read_functions(syms: dict[str, Any]) -> list[Function]:
    """The functions of every section."""
    return [
        Function(
            func["name"], func["vram"], func["vram"] + func["size"], section["rom"] + func["vram"] - section["vram"]
        )
        for section in syms["section"]
        for func in section.get("functions", [])
    ]


def patches_for(functions: list[Function], rom: bytes) -> list[tuple[str, int, int, str]]:
    """Each patch: the function it is in, the instruction's address, its new word and what that is."""
    starts = {func.start: func for func in functions}
    calls: dict[int, list[tuple[Function, int]]] = {}  # a callee's start: who calls it, and where
    for func in functions:
        for pc, instr in func.words(rom):
            if instr >> 26 == OP_JAL:
                calls.setdefault(jump_target(pc, instr), []).append((func, pc))

    found: list[tuple[str, int, int, str]] = []
    for callee in functions:
        callers = calls.get(callee.start, [])
        leaves = {
            target
            for pc, instr in callee.words(rom)
            if (target := jump_target(pc, instr) if instr >> 26 == OP_J else branch_target(pc, instr)) is not None
            and not callee.start <= target < callee.end
        }
        into = [(caller, pc) for caller, pc in callers if any(caller.start < target < caller.end for target in leaves)]
        if not into:
            continue
        # One call, whichever functions hold it: a function that begins inside another holds the same instructions.
        sites = {pc for _, pc in callers}
        if len(sites) != 1:
            sys.exit(
                f"{callee.name} returns for its caller and is called from {len(sites)} places: one is all this mends"
            )
        (site,) = sites
        back = site + AFTER_CALL
        if back not in starts:
            sys.exit(f"0x{back:08X}, where {callee.name} comes back, is no function: tools/find_funcs.py makes it one")
        print(f"{callee.name} returns for its caller: called at 0x{site:08X}")
        found.extend(
            (holder.name, site, jump_to(callee.start), f"j {callee.name}, for jal")
            for holder in functions
            if holder.start <= site < holder.end
        )
        found.extend(
            (holder.name, pc, jump_to(back), f"j 0x{back:08X}, for jr $ra")
            for pc, instr in callee.words(rom)
            if instr == JR_RA
            for holder in functions
            if holder.start <= pc < holder.end
        )
    return found


def main() -> None:
    """Find the functions that return for their caller and write their patches into the config."""
    functions = read_functions(tomllib.loads(Path(sys.argv[1]).read_text()))
    rom = Path(sys.argv[2]).read_bytes()
    lines = [BEGIN]
    for name, pc, value, what in patches_for(functions, rom):
        lines += [
            "[[patches.instruction]]",
            f'func = "{name}"',
            f"vram = 0x{pc:08X}",
            f"value = 0x{value:08X} # {what}",
            "",
        ]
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
