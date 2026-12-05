"""Finds the functions in A2AE's code segments and writes an N64Recomp symbols file.

A walk from code known to be good, as a disassembler does it:

- Vanilla functions whose bytes A2AE left alone keep the decomp's names and sizes.
- Every other start is a candidate: a vanilla start Troll Engine wrote over, the first
  address of each of Troll Engine's segments, code found after a function's end, and the
  targets of each live function's `jal`, and of its `j` and branches that leave it.
- A function ends at the delay slot of a `jr ra`, or of a `j` out of it, that no branch of
  its own jumps past.
- A candidate that is not reached by a call and decodes as something no compiler writes
  (traps, invalid opcodes) is data and is dropped: Troll Engine keeps tables in the space a
  rewritten function left over.

For the multiplayer ROM (B3313 Multiplayer's Bee/a2ae-multiplayer.z64), `--multiplayer <its
TrollEngine/Multiplayer folder> <the ROM's .sym>` adds the multiplayer code segment: each
object's `.text`, placed where the .sym puts its global functions and checked against the ROM,
is a segment of its own, so the data between objects is never walked; segment.asm's
hand-written code is another.

Usage: find_funcs.py <vanilla syms.toml> <vanilla.z64> <a2ae.z64> <out syms.toml> [extra starts file]
    [--multiplayer <Multiplayer folder> <rom.sym>]
"""

import bisect
import hashlib
import struct
import sys
import tomllib
from dataclasses import dataclass
from pathlib import Path

import rabbitizer
import xxhash


@dataclass
class Segment:
    name: str
    rom: int
    vram: int
    size: int
    text_end: int = 0  # 0 until known
    # Whether code after a function's end is taken for another; not where data and code mix.
    gaps: bool = True

    def contains(self, vram: int) -> bool:
        return self.vram <= vram < (self.text_end or self.vram + self.size)

    def word(self, rom: bytes, vram: int) -> int:
        offset = self.rom + vram - self.vram
        return int.from_bytes(rom[offset : offset + 4], "big")


# A2AE's code: the game's three segments, Troll Engine's two (AI/ai segment.asm) and
# B3313's crash screen (crashfix.asm).
SEGMENTS = [
    Segment(".main", 0x1000, 0x80246000, 0xF4580),
    Segment(".engine", 0xF5580, 0x80378800, 0x13490),
    Segment(".goddard", 0x21F4C0, 0x8016F000, 0x4A9E0),
    Segment(".aiseg1", 0x10C280, 0x80367460, 0x113A0),
    Segment(".aiseg2p2", 0x193440, 0x807EB000, 0x9000),
    Segment(".seg56", 0x3D0DC0, 0x80560000, 0x10000, gaps=False),
    # The old ROM hacks' custom code area, ROM 0x1200000 at 0x80400000, which is also
    # segment 0x13, the behavior scripts: code and data mixed.
    Segment(".rm", 0x1200000, 0x80400000, 0x10000, gaps=False),
    # Kaze's code (Objects/corrupt/kazeshit.asm): ROM 0x7D7800 to 0x7E0000 at 0x807F7800.
    Segment(".kaze", 0x7D7800, 0x807F7800, 0x8800, gaps=False),
]

OP_SPECIAL, OP_REGIMM, OP_J, OP_JAL, OP_COP0 = 0, 1, 2, 3, 16
BRANCH_OPS = {4, 5, 6, 7, 20, 21, 22, 23}
TRAP_FUNCTS = {0x30, 0x31, 0x32, 0x33, 0x34, 0x36}
# What IDO never writes for game code: coprocessor 0 (libultra's exception code, which is
# kept), coprocessors 2 and 3, cache, the linked and 64-bit coprocessor loads and stores, and
# the unaligned doubleword stores (display lists' 0xB4 to 0xB7 commands decode as those).
UNCOMPILED_OPS = {
    0x10,
    0x12,
    0x13,
    0x2C,
    0x2D,
    0x2F,
    0x30,
    0x32,
    0x34,
    0x36,
    0x38,
    0x3A,
    0x3C,
    0x3E,
}
# Zero words in a row that end a function, as no compiler writes so many nops together.
PADDING_WORDS = 4
RA = 31

# Kinds of start: a kept function is exact, a called one is surely code, a maybe may be data.
KEPT, CALLED, MAYBE = 0, 1, 2


def branch_target(pc: int, instr: int) -> int | None:
    op = instr >> 26
    regimm_branch = op == OP_REGIMM and ((instr >> 16) & 0x1F) in (0, 1, 2, 3, 16, 17, 18, 19)
    cop1_branch = op == 17 and ((instr >> 21) & 0x1F) == 8
    if op in BRANCH_OPS or regimm_branch or cop1_branch:
        offset = instr & 0xFFFF
        if offset & 0x8000:
            offset -= 0x10000
        return pc + 4 + offset * 4
    return None


def jump_target(pc: int, instr: int) -> int:
    return ((pc + 4) & 0xF0000000) | ((instr & 0x03FFFFFF) << 2)


def is_jr_ra(instr: int) -> bool:
    return instr >> 26 == OP_SPECIAL and instr & 0x3F == 8 and (instr >> 21) & 0x1F == RA


def sp_adjustment(instr: int) -> int:
    """What `addiu $sp, $sp, n` adds to $sp (0 for any other instruction)."""
    if instr >> 16 != 0x27BD:
        return 0
    n = instr & 0xFFFF
    return n - 0x10000 if n & 0x8000 else n


def segment_of(vram: int) -> Segment | None:
    return next((seg for seg in SEGMENTS if seg.contains(vram)), None)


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
        leaves = instr >> 26 == OP_J and not start <= jump_target(pc, instr) <= pc
        if (is_jr_ra(instr) or leaves) and pc + 8 > furthest:
            return min(pc + 8, limit)
        pc += 4
    return limit


def compiled(instr: int, pc: int) -> bool:
    """Whether `instr` is one a compiler writes in game code."""
    if not rabbitizer.Instruction(instr, vram=pc).isValid():
        return False
    if instr >> 26 == OP_SPECIAL and instr & 0x3F in TRAP_FUNCTS:
        return False
    if instr >> 26 in (OP_J, OP_JAL) and segment_of(jump_target(pc, instr)) is None:
        return False  # a jump to no code
    return instr >> 26 not in UNCOMPILED_OPS


def plausible(rom: bytes, seg: Segment, start: int, end: int) -> bool:
    """Whether every word from `start` to `end` is an instruction a compiler writes, and
    the run ends at a return or a jump out."""
    if end <= start:
        return False
    last = seg.word(rom, end - 8)
    return is_jr_ra(last) or last >> 26 == OP_J


def targets_in(rom: bytes, seg: Segment, start: int, end: int) -> set[int]:
    """What the function calls, and where it jumps or branches out of itself."""
    found = set()
    for pc in range(start, end, 4):
        instr = seg.word(rom, pc)
        if instr >> 26 == OP_JAL:
            found.add(jump_target(pc, instr))
            continue
        target = jump_target(pc, instr) if instr >> 26 == OP_J else branch_target(pc, instr)
        if target is not None and not start <= target < end:
            found.add(target)
    return {target for target in found if segment_of(target)}


def inside_kept(kept: dict[int, int], target: int) -> bool:
    """Whether `target` lies inside, not at the start of, a function A2AE left alone."""
    return any(start < target < start + size for start, size in kept.items())


def walk(rom: bytes, kept: dict[int, int], starts: dict[int, int]) -> dict[int, int]:
    """Each live function's end, by its start."""
    overlapping: set[int] = set()
    while True:
        functions: dict[int, int] = {}
        found: dict[int, int] = {}
        ordered = sorted(s for s in starts if segment_of(s))
        hard = [s for s in ordered if starts[s] != MAYBE]
        covered_to = 0
        for start in ordered:
            kind = starts[start]
            if kind == MAYBE and start < covered_to:
                continue  # inside the function before it
            seg = segment_of(start)
            assert seg is not None
            nxt = next((s for s in hard if s > start), None)
            limit = nxt if nxt is not None and segment_of(nxt) is seg else seg.text_end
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
            for target in targets_in(rom, seg, start, end):
                if inside_kept(kept, target):
                    continue  # as libultra's exception labels branch into __osException
                if starts.get(target, MAYBE) == MAYBE:
                    found[target] = CALLED  # a call makes a maybe sure
            pc = end
            while pc < limit and seg.word(rom, pc) == 0:
                pc += 4
            if seg.gaps and pc < limit and pc not in starts:
                found[pc] = MAYBE
        if not found:
            break
        starts.update(found)
    ordered = sorted(functions)
    for index, start in enumerate(ordered[:-1]):
        if start not in overlapping:
            functions[start] = min(functions[start], ordered[index + 1])
    return functions


def ends_cleanly(rom: bytes, seg: Segment, end: int) -> bool:
    """Whether the instruction before the delay slot ending at `end` returns or jumps out."""
    last = seg.word(rom, end - 8)
    return is_jr_ra(last) or last >> 26 == OP_J


# The multiplayer code's hand-written functions (Multiplayer/segment.asm), which no object holds.
HAND_WRITTEN = ("mp_update_rtc_entry",)


def read_sym(path: Path) -> dict[str, int]:
    """An armips .sym file's labels (lowercased by armips), without its data markers and
    local labels."""
    labels = {}
    for line in path.read_text().splitlines():
        address, _, name = line.partition(" ")
        if name and name[0] not in ".@":
            labels[name] = int(address, 16)
    return labels


def elf_text(path: Path) -> tuple[bytes, dict[str, int], set[int]]:
    """An IDO object's `.text`, the offsets of the global functions defined in it, and the
    offsets its relocations change (which the ROM holds resolved)."""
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
    symtab = next(h for h in headers if h[1] == 2)  # SHT_SYMTAB
    strings = headers[symtab[6]][4]
    funcs = {}
    for at in range(symtab[4], symtab[4] + symtab[5], 16):
        name_offset, value, _, info, _, shndx = struct.unpack_from(">IIIBBH", data, at)
        if info == 0x12 and shndx == text_index:  # STB_GLOBAL, STT_FUNC
            start = strings + name_offset
            funcs[data[start : data.index(b"\0", start)].decode().lower()] = value
    relocated = set()
    if ".rel.text" in by_name:
        rel = by_name[".rel.text"][1]
        relocated = {word(at) for at in range(rel[4], rel[4] + rel[5], 8)}
    return data[text[4] : text[4] + text[5]], funcs, relocated


def multiplayer_segments(folder: Path, sym: Path, rom: bytes) -> dict[int, str]:
    """Adds the multiplayer code segment's code to SEGMENTS and gives the names of its
    functions, by address. Stops if an object's code is not where the .sym says, as when the
    objects were built again after the ROM."""
    labels = read_sym(sym)
    seg_rom, seg_vram = labels["mpseg_romstart"], labels["mpseg_start"]
    seg_end = labels["mpseg_end"]
    names = {}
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
        if not inside and seg is None:
            sys.exit(f"{path.name}: {base:08X} is in no code segment")
        rom_at = seg_rom + base - seg_vram if inside else seg.rom + base - seg.vram
        for offset in range(0, len(text), 4):
            if (
                offset not in relocated
                and rom[rom_at + offset : rom_at + offset + 4] != text[offset : offset + 4]
            ):
                sys.exit(
                    f"{path.name}: its code differs from the ROM's at {base + offset:08X}: rebuilt since?"
                )
        if inside:
            SEGMENTS.append(Segment(f".mp_{path.stem}", rom_at, base, len(text)))
        names.update({base + offset: name for name, offset in funcs.items()})
    hand = sorted(labels[name] for name in HAND_WRITTEN)
    SEGMENTS.append(
        Segment(
            ".mp_asm", seg_rom + hand[0] - seg_vram, hand[0], seg_end - hand[0], seg_end, gaps=False
        )
    )
    names.update({labels[name]: name for name in HAND_WRITTEN})
    return names


def main() -> None:
    args = sys.argv[1:]
    multiplayer = None
    if "--multiplayer" in args:
        at = args.index("--multiplayer")
        multiplayer = (Path(args[at + 1]), Path(args[at + 2]))
        del args[at : at + 3]
    vanilla_syms = tomllib.loads(Path(args[0]).read_text())
    vanilla = Path(args[1]).read_bytes()
    rom = Path(args[2]).read_bytes()

    kept: dict[int, int] = {}  # start -> size, of functions A2AE left alone
    names: dict[int, str] = {}
    starts: dict[int, int] = {}
    if multiplayer:
        multiplayer_names = multiplayer_segments(*multiplayer, rom)
        names.update(multiplayer_names)
        starts.update(dict.fromkeys(multiplayer_names, CALLED))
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
                while vram < func["vram"] + func["size"] and not rom[start : start + 4].strip(
                    b"\0"
                ):
                    vram, start = vram + 4, start + 4
                starts[vram] = MAYBE
            last = max(last, func["vram"] + func["size"])
        seg = next(s for s in SEGMENTS if s.name == section["name"])
        seg.text_end = last

    for seg in SEGMENTS:
        if not seg.text_end:
            returns = [
                pc + 8
                for pc in range(seg.vram, seg.vram + seg.size, 4)
                if is_jr_ra(seg.word(rom, pc))
            ]
            seg.text_end = max(returns, default=seg.vram)
            if seg.gaps:
                starts[seg.vram] = CALLED
    if len(args) > 4:
        for line in Path(args[4]).read_text().split():
            starts[int(line, 16)] = CALLED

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
    write_syms(functions, names, rom, args[3])


def pointed_at(
    rom: bytes, kept: dict[int, int], functions: dict[int, int], sure: set[int]
) -> set[int]:
    """Code addresses outside every known function that a data word, or a `lui` with an
    `addiu` or `ori` in code, makes: where a function may start that no call names. Adds to
    `sure` the starts inside known functions that data names, which only a sure start splits."""
    ordered = sorted(functions)
    in_code = bytearray(len(rom))
    for start, end in functions.items():
        seg = segment_of(start)
        assert seg is not None
        in_code[seg.rom + start - seg.vram : seg.rom + end - seg.vram] = b"\1" * (end - start)

    def free(vram: int) -> bool:
        if vram % 4 or segment_of(vram) is None:
            return False
        index = bisect.bisect_right(ordered, vram) - 1
        return index < 0 or vram >= functions[ordered[index]]

    def containing(vram: int) -> int | None:
        index = bisect.bisect_right(ordered, vram) - 1
        return ordered[index] if index >= 0 and vram < functions[ordered[index]] else None

    def stops_before(vram: int) -> bool:
        """Whether the code before `vram` cannot run on into it: a `jr`, `j` or `b` and its
        delay slot end there."""
        seg = segment_of(vram)
        assert seg is not None
        last = seg.word(rom, vram - 8)
        jr = last >> 26 == OP_SPECIAL and last & 0x3F == 8
        return jr or last >> 26 == OP_J or last >> 16 == 0x1000

    found = set()
    words = [word for (word,) in struct.iter_unpack(">I", rom)]
    for offset, word in enumerate(words):
        if not 0x8016F000 <= word < 0x80800000 or in_code[offset * 4]:
            continue
        if free(word):
            found.add(word)
            continue
        # A pointer into a rewritten function, alone and after code that cannot run on into
        # it, is a function Troll Engine put in the room the rewrite left (init_camera holds
        # one, in a camera table); a jump table is a run of pointers into one function.
        inside = containing(word) if word % 4 == 0 and segment_of(word) else None
        if inside is None or inside in kept or word == inside:
            continue
        neighbors = (words[offset - 1], words[offset + 1])
        if any(containing(n) == inside for n in neighbors if 0x8016F000 <= n < 0x80800000):
            continue
        if stops_before(word):
            sure.add(word)
    for start, end in functions.items():
        seg = segment_of(start)
        assert seg is not None
        upper: dict[int, int] = {}
        for pc in range(start, end, 4):
            instr = seg.word(rom, pc)
            op, rs, rt, imm = instr >> 26, (instr >> 21) & 31, (instr >> 16) & 31, instr & 0xFFFF
            if op == 0x0F:  # lui
                upper[rt] = imm << 16
            elif op in (0x09, 0x0D) and rs in upper:  # addiu, ori
                low = imm - 0x10000 if op == 0x09 and imm & 0x8000 else imm
                address = (upper[rs] + low) & 0xFFFFFFFF if op == 0x09 else upper[rs] | imm
                if free(address):
                    found.add(address)
    return found


def rom_table(rom: bytes) -> list[str]:
    """The ROM the file is made for, which the load-time build checks (live_recomp.cpp's
    check_configuration): its XXH3, as the runtime checks a ROM by, and its SHA-256, for people."""
    return [
        "# The ROM these functions are in: the load-time build refuses to run from a file made for",
        "# another (tools/recomp_a2ae.sh mp copies this table into a2ae-mp.toml).",
        "[rom]",
        f'xxh3 = "{xxhash.xxh3_64_intdigest(rom):016x}"',
        f'sha256 = "{hashlib.sha256(rom).hexdigest()}"',
        "",
    ]


def write_syms(functions: dict[int, int], names: dict[int, str], rom: bytes, path: str) -> None:
    lines = ["# A2AE's functions, from tools/find_funcs.py", *rom_table(rom)]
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
    Path(path).write_text("\n".join(lines), newline="\n")


if __name__ == "__main__":
    main()
