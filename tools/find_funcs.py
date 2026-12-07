"""Find the functions in a B3313 ROM's code segments and write an N64Recomp symbols file.

A walk from code known to be good, as a disassembler does it:

- Vanilla functions whose bytes B3313 left alone keep the decomp's names and sizes.
- Every other start is a candidate: a vanilla start Troll Engine wrote over, the first
  address of each of Troll Engine's segments, code found after a function's end, and the
  targets of each live function's `jal`, and of its `j` and branches that leave it.
- A function ends at the delay slot of a `jr ra`, or of a `j` out of it, that no branch of
  its own jumps past.
- A candidate that is not reached by a call and decodes as something no compiler writes
  (traps, invalid opcodes) is data and is dropped: Troll Engine keeps tables in the space a
  rewritten function left over.

For a multiplayer ROM (B3313 Extended Multiplayer's Bee/<version>-multiplayer.z64), `--multiplayer <its
TrollEngine/Multiplayer folder> <the ROM's .sym>` adds the multiplayer code segment: each
object's `.text`, placed where the .sym puts its global functions and checked against the ROM,
is a segment of its own, so the data between objects is never walked; segment.asm's
hand-written code is another.

Usage: find_funcs.py <vanilla syms.toml> <vanilla.z64> <b3313.z64> <out syms.toml> [tools/versions/<version>.txt]
    [--multiplayer <Multiplayer folder> <rom.sym>]
"""

import argparse
import bisect
import hashlib
import struct
import sys
import tomllib
from dataclasses import dataclass
from pathlib import Path
from typing import Any

import rabbitizer
import xxhash


@dataclass
class Segment:
    """A span of the ROM loaded at a fixed address, which may hold code."""

    name: str
    rom: int
    vram: int
    size: int
    text_end: int = 0  # 0 until known
    # Whether code after a function's end is taken for another; not where data and code mix.
    gaps: bool = True

    def contains(self, vram: int) -> bool:
        """Whether `vram` lies in the segment's code."""
        return self.vram <= vram < (self.text_end or self.vram + self.size)

    def word(self, rom: bytes, vram: int) -> int:
        """The word the segment loads at `vram`."""
        offset = self.rom + vram - self.vram
        return int.from_bytes(rom[offset : offset + 4], "big")


# B3313's code, at the same places in each version: the game's three segments, Troll Engine's two
# (AI/ai segment.asm) and B3313's crash screen (crashfix.asm).
SEGMENTS = [
    Segment(".main", 0x1000, 0x80246000, 0xF4580),
    Segment(".engine", 0xF5580, 0x80378800, 0x13490),
    Segment(".goddard", 0x21F4C0, 0x8016F000, 0x4A9E0),
    Segment(".aiseg1", 0x10C280, 0x80367460, 0x113A0),
    # The second segment's first half holds models, with their geo layouts' functions at its start; nothing calls
    # them but a geo layout, which holds their addresses.
    Segment(".aiseg2p1", 0x188440, 0x807E0000, 0xB000),
    Segment(".aiseg2p2", 0x193440, 0x807EB000, 0x9000),
    Segment(".seg56", 0x3D0DC0, 0x80560000, 0x10000, gaps=False),
    # The old ROM hacks' custom code area, ROM 0x1200000 at 0x80400000, which is also
    # segment 0x13, the behavior scripts: code and data mixed.
    Segment(".rm", 0x1200000, 0x80400000, 0x10000, gaps=False),
    # Kaze's code (Objects/corrupt/kazeshit.asm): ROM 0x7D7800 to 0x7E0000 at 0x807F7800.
    Segment(".kaze", 0x7D7800, 0x807F7800, 0x8800, gaps=False),
    # The block after Kaze's code, loaded past the custom code area: behavior scripts, then the functions they call.
    Segment(".rm2", 0x7E0000, 0x80410000, 0x1000, gaps=False),
    # One function in the data level 4 loads at 0x80720000 (ROM 0x860EF0), which a geo layout of that level calls.
    Segment(".level4", 0x871260, 0x80730370, 0x74, gaps=False),
]
# Where a data word may point to code: from the lowest code segment (.goddard) to the end of the
# expansion pak's memory.
CODE_ADDRESSES = range(0x8016F000, 0x80800000)
# The words of the game's scripts that come before a function's address.
BHV_CALL_NATIVE = 0x0C000000
# How far past a vanilla function's start, over blanked instructions, a function is still taken for it.
SHIFTED_START_MOST = 16
GEO_ASM = 0x18000000

# The MIPS instructions' opcodes and fields decoded here, by the VR4300 manual's names.
OP_SPECIAL, OP_REGIMM, OP_J, OP_JAL, OP_BEQ = 0x00, 0x01, 0x02, 0x03, 0x04
OP_ADDIU, OP_ORI, OP_LUI, OP_COP1 = 0x09, 0x0D, 0x0F, 0x11
BRANCH_OPS = {0x04, 0x05, 0x06, 0x07, 0x14, 0x15, 0x16, 0x17}  # beq, bne, blez, bgtz and their -l forms
REGIMM_BRANCHES = {0x00, 0x01, 0x02, 0x03, 0x10, 0x11, 0x12, 0x13}  # bltz, bgez, their -l and -al forms
COP1_BC = 0x08  # the rs field of bc1f, bc1t, bc1fl and bc1tl
FUNCT_JR = 0x08
TRAP_FUNCTS = {0x30, 0x31, 0x32, 0x33, 0x34, 0x36}
# What IDO never writes for game code: coprocessor 0 (libultra's exception code, which is
# kept), coprocessors 2 and 3, cache, the linked and 64-bit coprocessor loads and stores, and
# the unaligned doubleword stores (display lists' 0xB4 to 0xB7 commands decode as those).
UNCOMPILED_OPS = {0x10, 0x12, 0x13, 0x2C, 0x2D, 0x2F, 0x30, 0x32, 0x34, 0x36, 0x38, 0x3A, 0x3C, 0x3E}
ZERO, SP, RA = 0, 29, 31
# Zero words in a row that end a function, as no compiler writes so many nops together.
PADDING_WORDS = 4

# Kinds of start: a kept function is exact, a called one is surely code, a maybe may be data.
KEPT, CALLED, MAYBE = 0, 1, 2

# The multiplayer code's hand-written functions (Multiplayer/segment.asm), which no object holds.
HAND_WRITTEN = ("mp_update_rtc_entry",)

# The ELF fields read from an IDO object.
SHT_SYMTAB = 2
GLOBAL_FUNCTION = 0x12  # st_info of STB_GLOBAL and STT_FUNC


def opcode(instr: int) -> int:
    """The instruction's primary opcode."""
    return instr >> 26


def rs(instr: int) -> int:
    """The instruction's rs field."""
    return (instr >> 21) & 0x1F


def rt(instr: int) -> int:
    """The instruction's rt field."""
    return (instr >> 16) & 0x1F


def funct(instr: int) -> int:
    """The function field of a SPECIAL instruction."""
    return instr & 0x3F


def signed_immediate(instr: int) -> int:
    """The instruction's 16-bit immediate, sign-extended."""
    immediate = instr & 0xFFFF
    return immediate - 0x10000 if immediate & 0x8000 else immediate


def branch_target(pc: int, instr: int) -> int | None:
    """Where the branch at `pc` goes, or None if `instr` is no branch."""
    op = opcode(instr)
    regimm_branch = op == OP_REGIMM and rt(instr) in REGIMM_BRANCHES
    cop1_branch = op == OP_COP1 and rs(instr) == COP1_BC
    if op in BRANCH_OPS or regimm_branch or cop1_branch:
        return pc + 4 + signed_immediate(instr) * 4
    return None


def jump_target(pc: int, instr: int) -> int:
    """Where the `j` or `jal` at `pc` goes."""
    return ((pc + 4) & 0xF0000000) | ((instr & 0x03FFFFFF) << 2)


def is_jr(instr: int) -> bool:
    """Whether `instr` is a `jr`, through any register."""
    return opcode(instr) == OP_SPECIAL and funct(instr) == FUNCT_JR


def is_jr_ra(instr: int) -> bool:
    """Whether `instr` is a return, `jr $ra`."""
    return is_jr(instr) and rs(instr) == RA


def is_b(instr: int) -> bool:
    """Whether `instr` is an unconditional branch, `beq $zero, $zero`."""
    return opcode(instr) == OP_BEQ and rs(instr) == ZERO and rt(instr) == ZERO


def sp_adjustment(instr: int) -> int:
    """What `addiu $sp, $sp, n` adds to $sp (0 for any other instruction)."""
    if opcode(instr) != OP_ADDIU or rs(instr) != SP or rt(instr) != SP:
        return 0
    return signed_immediate(instr)


def opens_frame(instr: int) -> bool:
    """Whether `instr` takes a stack frame, `addiu $sp, $sp, -n`, as a function's first instructions do."""
    return sp_adjustment(instr) < 0


def segment_of(vram: int) -> Segment | None:
    """The segment whose code holds `vram`, if any."""
    return next((seg for seg in SEGMENTS if seg.contains(vram)), None)


def segment_at(vram: int) -> Segment:
    """The segment whose code holds `vram`, which must be one."""
    seg = segment_of(vram)
    if seg is None:
        msg = f"{vram:08X} is in no code segment"
        raise ValueError(msg)
    return seg


def function_end(rom: bytes, seg: Segment, start: int, limit: int) -> int:
    """The address after the last instruction of the function at `start`."""
    furthest = start
    frame = 0  # bytes the function has taken off $sp and not yet given back
    pc = start
    while pc < limit:
        instr = seg.word(rom, pc)
        if not compiled(instr, pc):
            return pc  # data follows: hand-written code may run on past a return
        # Zeros are padding only outside a stack frame: Kaze's func_807F8180 keeps 15 nops
        # between a call and its epilogue, and cut there it returned with $sp 0x18 low.
        padding = all(seg.word(rom, pc + 4 * i) == 0 for i in range(PADDING_WORDS))
        if pc >= furthest and frame == 0 and padding:
            return pc  # padding, not code: nothing branches past it
        frame = max(0, frame - sp_adjustment(instr))
        target = branch_target(pc, instr)
        if target is not None and target > furthest:
            furthest = target
        leaves = opcode(instr) == OP_J and not start <= jump_target(pc, instr) <= pc
        if (is_jr_ra(instr) or leaves) and pc + 8 > furthest:
            return min(pc + 8, limit)
        pc += 4
    return limit


def compiled(instr: int, pc: int) -> bool:
    """Whether `instr` is one a compiler writes in game code."""
    if not rabbitizer.Instruction(instr, vram=pc).isValid():
        return False
    if opcode(instr) == OP_SPECIAL and funct(instr) in TRAP_FUNCTS:
        return False
    if opcode(instr) in (OP_J, OP_JAL) and segment_of(jump_target(pc, instr)) is None:
        return False  # a jump to no code
    return opcode(instr) not in UNCOMPILED_OPS


def ends_cleanly(rom: bytes, seg: Segment, end: int) -> bool:
    """Whether the instruction before the delay slot ending at `end` returns or jumps out."""
    last = seg.word(rom, end - 8)
    return is_jr_ra(last) or opcode(last) == OP_J


def plausible(rom: bytes, seg: Segment, start: int, end: int) -> bool:
    """Whether the run from `start` to `end` may be a function.

    It must hold an instruction and end at a return or a jump out; function_end has already
    stopped it at any word no compiler writes.
    """
    return end > start and ends_cleanly(rom, seg, end)


def targets_in(rom: bytes, seg: Segment, start: int, end: int) -> set[int]:
    """What the function calls, and where it jumps or branches out of itself."""
    found: set[int] = set()
    for pc in range(start, end, 4):
        instr = seg.word(rom, pc)
        if opcode(instr) == OP_JAL:
            found.add(jump_target(pc, instr))
            continue
        target = jump_target(pc, instr) if opcode(instr) == OP_J else branch_target(pc, instr)
        if target is not None and not start <= target < end:
            found.add(target)
    return {target for target in found if segment_of(target)}


def inside_kept(kept: dict[int, int], target: int) -> bool:
    """Whether `target` lies inside, not at the start of, a function B3313 left alone."""
    return any(start < target < start + size for start, size in kept.items())


def walk(rom: bytes, kept: dict[int, int], starts: dict[int, int]) -> dict[int, int]:
    """Each live function's end, by its start, walking until no new start is found."""
    overlapping: set[int] = set()
    while True:
        functions, found = walk_once(rom, kept, starts, overlapping)
        if not found:
            break
        starts.update(found)
    ordered = sorted(functions)
    for index, start in enumerate(ordered[:-1]):
        if start not in overlapping:
            functions[start] = min(functions[start], ordered[index + 1])
    return functions


def walk_once(
    rom: bytes, kept: dict[int, int], starts: dict[int, int], overlapping: set[int]
) -> tuple[dict[int, int], dict[int, int]]:
    """One pass over the starts: each live function's end, and the new starts its code names.

    Adds to `overlapping` the functions that run on into the next one.
    """
    functions: dict[int, int] = {}
    found: dict[int, int] = {}
    ordered = sorted(s for s in starts if segment_of(s))
    hard = [s for s in ordered if starts[s] != MAYBE]
    covered_to = 0
    for start in ordered:
        kind = starts[start]
        if kind == MAYBE and start < covered_to:
            continue  # inside the function before it
        seg = segment_at(start)
        nxt = next((s for s in hard if s > start), None)
        limit = nxt if nxt is not None and segment_of(nxt) is seg else seg.text_end
        if kind == MAYBE and start < limit and all(seg.word(rom, pc) == 0 for pc in range(start, limit, 4)):
            continue  # zeros up to a function that is sure: a variable Troll Engine keeps before it
        end = start + kept[start] if kind == KEPT else function_end(rom, seg, start, limit)
        if kind != KEPT and end == limit and limit in starts and not ends_cleanly(rom, seg, end):
            # It runs on into the next function, as Troll Engine's code does where two
            # functions share their ends: it takes the rest of that one too.
            end = function_end(rom, seg, start, seg.text_end)
            overlapping.add(start)
        if kind == MAYBE and not plausible(rom, seg, start, end):
            continue  # data
        functions[start] = end
        covered_to = end
        found.update(new_starts(kept, starts, targets_in(rom, seg, start, end)))
        gap = code_after(rom, seg, end, limit)
        if gap is not None and gap not in starts:
            found[gap] = MAYBE
    return functions, found


def new_starts(kept: dict[int, int], starts: dict[int, int], targets: set[int]) -> dict[int, int]:
    """The starts that a function's calls and jumps out, `targets`, make sure of."""
    found: dict[int, int] = {}
    for target in targets:
        if inside_kept(kept, target):
            continue  # as libultra's exception labels branch into __osException
        if starts.get(target, MAYBE) == MAYBE:
            found[target] = CALLED  # a call makes a maybe sure
    return found


def code_after(rom: bytes, seg: Segment, end: int, limit: int) -> int | None:
    """Where code may begin after a function ending at `end`, past its padding.

    None where the segment mixes code and data, or nothing but padding is left before `limit`.
    """
    pc = end
    while pc < limit and seg.word(rom, pc) == 0:
        pc += 4
    return pc if seg.gaps and pc < limit else None


def read_sym(path: Path) -> dict[str, int]:
    """An armips .sym file's labels, lowercased by armips, without its data markers and local labels."""
    labels: dict[str, int] = {}
    for line in path.read_text().splitlines():
        address, _, name = line.partition(" ")
        if name and name[0] not in ".@":
            labels[name] = int(address, 16)
    return labels


def elf_text(path: Path) -> tuple[bytes, dict[str, int], set[int]]:
    """An IDO object's `.text`, its global functions' offsets, and the offsets its relocations change.

    The ROM holds the relocated words resolved, so they are not compared.
    """
    data = path.read_bytes()

    def half(at: int) -> int:
        return int.from_bytes(data[at : at + 2], "big")

    def word(at: int) -> int:
        return int.from_bytes(data[at : at + 4], "big")

    shoff, count, names_index = word(0x20), half(0x30), half(0x32)
    headers = [struct.unpack_from(">10I", data, shoff + 40 * i) for i in range(count)]
    names_at = headers[names_index][4]

    def section_name(header: tuple[int, ...]) -> str:
        start = names_at + header[0]
        return data[start : data.index(b"\0", start)].decode()

    by_name = {section_name(h): (i, h) for i, h in enumerate(headers)}
    if ".text" not in by_name:
        return b"", {}, set()
    text_index, text = by_name[".text"]
    symtab = next(h for h in headers if h[1] == SHT_SYMTAB)
    strings = headers[symtab[6]][4]
    funcs: dict[str, int] = {}
    for at in range(symtab[4], symtab[4] + symtab[5], 16):
        name_offset, value, _, info, _, shndx = struct.unpack_from(">IIIBBH", data, at)
        if info == GLOBAL_FUNCTION and shndx == text_index:
            start = strings + name_offset
            funcs[data[start : data.index(b"\0", start)].decode().lower()] = value
    relocated: set[int] = set()
    if ".rel.text" in by_name:
        rel = by_name[".rel.text"][1]
        relocated = {word(at) for at in range(rel[4], rel[4] + rel[5], 8)}
    return data[text[4] : text[4] + text[5]], funcs, relocated


def multiplayer_segments(folder: Path, sym: Path, rom: bytes) -> dict[int, str]:
    """Add the multiplayer code segment's code to SEGMENTS, and give its functions' names by address.

    Stops if an object's code is not where the .sym says, as when the objects were built again
    after the ROM.
    """
    labels = read_sym(sym)
    seg_rom, seg_vram = labels["mpseg_romstart"], labels["mpseg_start"]
    seg_end = labels["mpseg_end"]
    names: dict[int, str] = {}
    for path in sorted(folder.glob("*.o")):
        text, funcs, relocated = elf_text(path)
        placed = {labels[name] - offset for name, offset in funcs.items() if name in labels}
        if not placed:
            continue  # no code (the font and the minimap's display lists)
        if len(placed) != 1:
            sys.exit(f"{path.name}: its functions are not where {sym.name} puts them")
        base = placed.pop()
        inside = seg_vram <= base < seg_end
        seg = None if inside else segment_of(base)
        if seg is None and not inside:
            sys.exit(f"{path.name}: {base:08X} is in no code segment")
        rom_at = seg.rom + base - seg.vram if seg is not None else seg_rom + base - seg_vram
        for offset in range(0, len(text), 4):
            if offset not in relocated and rom[rom_at + offset : rom_at + offset + 4] != text[offset : offset + 4]:
                sys.exit(f"{path.name}: its code differs from the ROM's at {base + offset:08X}: rebuilt since?")
        if inside:
            SEGMENTS.append(Segment(f".mp_{path.stem}", rom_at, base, len(text)))
        names.update({base + offset: name for name, offset in funcs.items()})
    hand = sorted(labels[name] for name in HAND_WRITTEN)
    SEGMENTS.append(Segment(".mp_asm", seg_rom + hand[0] - seg_vram, hand[0], seg_end - hand[0], seg_end, gaps=False))
    names.update({labels[name]: name for name in HAND_WRITTEN})
    return names


def read_vanilla(
    vanilla_syms: dict[str, Any], vanilla: bytes, rom: bytes, names: dict[int, str], starts: dict[int, int]
) -> dict[int, int]:
    """Take vanilla's functions as names and starts, and give the size of each B3313 left alone by its start.

    Sets each vanilla segment's text_end.
    """
    kept: dict[int, int] = {}
    for section in vanilla_syms["section"]:
        last = 0
        for func in section.get("functions", []):
            start = section["rom"] + func["vram"] - section["vram"]
            same = vanilla[start : start + func["size"]] == rom[start : start + func["size"]]
            names[func["vram"]] = func["name"]
            if same and func["size"]:
                kept[func["vram"]] = func["size"]
                starts[func["vram"]] = KEPT
            else:
                # A rewrite may begin after zero words (geo_process_camera's at +8), and
                # pointers name where its code begins.
                vram = func["vram"]
                while vram < func["vram"] + func["size"] and not rom[start : start + 4].strip(b"\0"):
                    vram, start = vram + 4, start + 4
                starts[vram] = MAYBE
            last = max(last, func["vram"] + func["size"])
        seg = next(s for s in SEGMENTS if s.name == section["name"])
        seg.text_end = last
    return kept


def find_text_ends(rom: bytes, starts: dict[int, int]) -> None:
    """Give each segment vanilla has no symbols for its text_end, after its last return.

    A segment with gaps of code also has its first address taken as a start.
    """
    for seg in SEGMENTS:
        if not seg.text_end:
            returns = [pc + 8 for pc in range(seg.vram, seg.vram + seg.size, 4) if is_jr_ra(seg.word(rom, pc))]
            seg.text_end = max(returns, default=seg.vram)
            if seg.gaps:
                starts[seg.vram] = CALLED


def read_extra(path: Path) -> list[tuple[int, str]]:
    """A version's starts and names (tools/versions/): a hexadecimal address a line, maybe a name, and `#` comments."""
    entries: list[tuple[int, str]] = []
    for line in path.read_text().splitlines():
        fields = line.partition("#")[0].split()
        if fields:
            entries.append((int(fields[0], 16), fields[1] if len(fields) > 1 else ""))
    return entries


def arguments() -> argparse.Namespace:
    """The command line's arguments."""
    parser = argparse.ArgumentParser(description=(__doc__ or "").splitlines()[0])
    parser.add_argument("vanilla_syms", type=Path, help="the decomp's symbols for vanilla Super Mario 64")
    parser.add_argument("vanilla", type=Path, help="vanilla Super Mario 64 (USA)")
    parser.add_argument("rom", type=Path, help="the B3313 ROM, unshifted")
    parser.add_argument("out", type=Path, help="the symbols file to write")
    parser.add_argument("extra", type=Path, nargs="?", help="more starts and names (tools/versions/<version>.txt)")
    parser.add_argument("--multiplayer", type=Path, nargs=2, metavar=("FOLDER", "SYM"))
    return parser.parse_args()


def main() -> None:
    """Find the functions and write the symbols file."""
    args = arguments()
    vanilla_syms = tomllib.loads(args.vanilla_syms.read_text())
    vanilla = args.vanilla.read_bytes()
    rom = args.rom.read_bytes()

    names: dict[int, str] = {}
    starts: dict[int, int] = {}
    if args.multiplayer:
        folder, sym = args.multiplayer
        multiplayer_names = multiplayer_segments(folder, sym, rom)
        names.update(multiplayer_names)
        starts.update(dict.fromkeys(multiplayer_names, CALLED))
    kept = read_vanilla(vanilla_syms, vanilla, rom, names, starts)
    find_text_ends(rom, starts)
    if args.extra:
        for start, name in read_extra(args.extra):
            starts[start] = CALLED
            if name:
                names[start] = name

    functions = walk(rom, kept, starts)
    # Functions reached only by pointer (behavior, geo and level script callbacks, the engine's
    # command tables, thread entries): each round's pointers may lie in code it found.
    while True:
        sure: set[int] = set()
        found = pointed_at(rom, kept, functions, sure) - starts.keys()
        # A sure start makes one taken for maybe sure: a maybe inside another function is
        # passed over (B3313's behavior scripts call a table of `b` stubs at 0x80405200).
        sure = {s for s in sure if starts.get(s, MAYBE) == MAYBE}
        if not found and not sure:
            break
        print(f"{len(found)} more starts from pointers, {len(sure)} inside functions")
        starts.update(dict.fromkeys(found, MAYBE))
        starts.update(dict.fromkeys(sure, CALLED))
        functions = walk(rom, kept, starts)
    # Where a function that returns for its caller comes back to is a function too (tools/caller_returns.py).
    while back := returns_for_callers(rom, functions) - {start for start, kind in starts.items() if kind != MAYBE}:
        print(f"{len(back)} more starts where a call comes back")
        starts.update(dict.fromkeys(back, CALLED))
        functions = walk(rom, kept, starts)
    name_shifted_starts(vanilla_syms, rom, functions, names)
    write_syms(functions, names, rom, args.out)


class Functions:
    """The functions found so far, asked where an address lies among them."""

    def __init__(self, functions: dict[int, int]) -> None:
        """Take each function's end by its start."""
        self.functions = functions
        self.ordered = sorted(functions)

    def containing(self, vram: int) -> int | None:
        """The start of the function `vram` lies in, if any."""
        index = bisect.bisect_right(self.ordered, vram) - 1
        return self.ordered[index] if index >= 0 and vram < self.functions[self.ordered[index]] else None

    def free(self, vram: int) -> bool:
        """Whether `vram` is a word of code that no function found holds."""
        return vram % 4 == 0 and segment_of(vram) is not None and self.containing(vram) is None


def name_shifted_starts(
    vanilla_syms: dict[str, Any], rom: bytes, functions: dict[int, int], names: dict[int, str]
) -> None:
    """Give a function that starts just past a vanilla one's blanked beginning the vanilla function's name.

    B3313 blanks the first instructions of some of the game's functions and calls them past the blanks
    (mario_execute_airborne_action at 0x8026FB10 for vanilla's 0x8026FB04): the function is the same one, and what
    hooks or calls it by name (the Lua mods' layer) should find it.
    """
    for section in vanilla_syms["section"]:
        for func in section.get("functions", []):
            start, seg = func["vram"], segment_of(func["vram"])
            if seg is None or start in functions:
                continue  # the vanilla start is a function here, and has the name
            pc = start
            while pc < start + SHIFTED_START_MOST and seg.word(rom, pc) == 0:
                pc += 4
            if pc != start and pc in functions and pc not in names:
                names[pc] = func["name"]


def returns_for_callers(rom: bytes, functions: dict[int, int]) -> set[int]:
    """Where each call comes back to whose callee may leave by a branch into the caller instead.

    A hand-written function that took no stack frame may do so, and the caller's end then returns for both.
    tools/caller_returns.py makes such a call a jump, and the callee's returns jumps back to these addresses.
    """
    known = Functions(functions)
    calls: dict[int, set[int]] = {}
    for start, end in functions.items():
        seg = segment_at(start)
        for pc in range(start, end, 4):
            instr = seg.word(rom, pc)
            if opcode(instr) == OP_JAL:
                calls.setdefault(jump_target(pc, instr), set()).add(pc)

    found: set[int] = set()
    for start, end in functions.items():
        seg = segment_at(start)
        for pc in range(start, end, 4):
            instr = seg.word(rom, pc)
            target = jump_target(pc, instr) if opcode(instr) == OP_J else branch_target(pc, instr)
            if target is None or start <= target < end:
                continue
            for site in calls.get(start, ()):
                caller = known.containing(site)
                if caller is not None and caller < target < functions[caller]:
                    found.add(site + 8)
    return found


def pointed_at(rom: bytes, kept: dict[int, int], functions: dict[int, int], sure: set[int]) -> set[int]:
    """Code addresses outside every known function, where a function may start that no call names.

    They are those a data word makes, or a `lui` with an `addiu` or `ori` in code. Adds to
    `sure` the starts inside known functions that data names, which only a sure start splits.
    """
    known = Functions(functions)
    return pointers_in_data(rom, kept, known, sure) | addresses_made_in_code(rom, known)


def stops_before(rom: bytes, vram: int) -> bool:
    """Whether the code before `vram` cannot run on into it: a `jr`, `j` or `b` and its delay slot end there."""
    last = segment_at(vram).word(rom, vram - 8)
    return is_jr(last) or opcode(last) == OP_J or is_b(last)


def pointers_in_data(rom: bytes, kept: dict[int, int], known: Functions, sure: set[int]) -> set[int]:
    """The free code addresses that words outside code hold.

    Adds to `sure` the pointers into rewritten functions that are starts of functions of their own.
    """
    in_code = bytearray(len(rom))
    for start, end in known.functions.items():
        seg = segment_at(start)
        in_code[seg.rom + start - seg.vram : seg.rom + end - seg.vram] = b"\1" * (end - start)

    found: set[int] = set()
    words = [word for (word,) in struct.iter_unpack(">I", rom)]
    for offset, word in enumerate(words):
        if word not in CODE_ADDRESSES or in_code[offset * 4]:
            continue
        if script_calls(words[offset - 1]) and named_by_script(rom, kept, word):
            # A script names the function outright, so it starts there even inside what was taken for another:
            # Troll Engine's variables lie before some, zeros that read as the function's first instructions.
            sure.add(word)
            continue
        if known.free(word):
            found.add(word)
            continue
        # A pointer into a rewritten function, alone and after code that cannot run on into
        # it, is a function Troll Engine put in the room the rewrite left (init_camera holds
        # one, in a camera table); a jump table is a run of pointers into one function.
        inside = known.containing(word) if word % 4 == 0 and segment_of(word) else None
        if inside is None or inside in kept or word == inside:
            continue
        if opens_frame(segment_at(word).word(rom, word)):
            # A table of functions names one that opens a stack frame, as no jump table's target does: tables
            # Troll Engine keeps before a function read as code, and the walk ran through them into it.
            sure.add(word)
            continue
        neighbors = (words[offset - 1], words[offset + 1])
        if any(known.containing(n) == inside for n in neighbors if n in CODE_ADDRESSES):
            continue
        if stops_before(rom, word):
            sure.add(word)
    return found


def script_calls(command: int) -> bool:
    """Whether `command` is the word of a script before the function it calls.

    A behavior script's CALL_NATIVE is 0x0C000000, and a geo layout's GEO_ASM 0x18 with its parameter in the low
    half; each is followed by the function's address.
    """
    return command == BHV_CALL_NATIVE or command & 0xFFFF0000 == GEO_ASM


def named_by_script(rom: bytes, kept: dict[int, int], vram: int) -> bool:
    """Whether a function may start at `vram`, which followed a script's call command in the ROM.

    Level data holds the same two words by chance, so the code there must run to a return or a jump out, or be one
    of B3313's stubs, a `b` to the function itself.
    """
    seg = segment_of(vram)
    if vram % 4 or seg is None or inside_kept(kept, vram):
        return False
    if is_b(seg.word(rom, vram)):
        return True
    return plausible(rom, seg, vram, function_end(rom, seg, vram, seg.text_end))


def addresses_made_in_code(rom: bytes, known: Functions) -> set[int]:
    """The free code addresses that a `lui` and an `addiu` or `ori` after it make in a known function."""
    found: set[int] = set()
    for start, end in known.functions.items():
        seg = segment_at(start)
        upper: dict[int, int] = {}
        for pc in range(start, end, 4):
            instr = seg.word(rom, pc)
            op, base = opcode(instr), rs(instr)
            if op == OP_LUI:
                upper[rt(instr)] = (instr & 0xFFFF) << 16
                continue
            if op == OP_ADDIU and base in upper:
                address = (upper[base] + signed_immediate(instr)) & 0xFFFFFFFF
            elif op == OP_ORI and base in upper:
                address = upper[base] | (instr & 0xFFFF)
            else:
                continue
            if known.free(address):
                found.add(address)
    return found


def rom_table(rom: bytes) -> list[str]:
    """The ROM the file is made for, which the load-time build checks (live_recomp.cpp's check_configuration).

    Its XXH3, as the runtime checks a ROM by, and its SHA-256, for people.
    """
    return [
        "# The ROM these functions are in: the load-time build refuses to run from a file made for",
        "# another (tools/recomp_a2ae.sh copies this table into <version>-mp.toml).",
        "[rom]",
        f'xxh3 = "{xxhash.xxh3_64_intdigest(rom):016x}"',
        f'sha256 = "{hashlib.sha256(rom).hexdigest()}"',
        "",
    ]


def write_syms(functions: dict[int, int], names: dict[int, str], rom: bytes, path: Path) -> None:
    """Write the symbols file: each segment and the functions found in it."""
    lines = ["# The ROM's functions, from tools/find_funcs.py", *rom_table(rom)]
    for seg in SEGMENTS:
        lines += [
            "[[section]]",
            f'name = "{seg.name}"',
            f"rom = 0x{seg.rom:08X}",
            f"vram = 0x{seg.vram:08X}",
            f"size = 0x{seg.size:X}",
            "",
            "functions = [",
        ]
        count = 0
        for start in sorted(functions):
            if segment_of(start) is not seg:
                continue
            name = names.get(start, f"func_{start:08X}")
            size = functions[start] - start
            lines.append(f'    {{ name = "{name}", vram = 0x{start:08X}, size = 0x{size:X} }},')
            count += 1
        lines += ["]", ""]
        print(f"{seg.name}: {count} functions, text to 0x{seg.text_end:08X}")
    path.write_text("\n".join(lines), newline="\n")


if __name__ == "__main__":
    main()
