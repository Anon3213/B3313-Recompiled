"""Write the font Lua mods' text is drawn in: src/lua/generated/font_data.inc.

sm64coopdx draws a mod's text in fonts of the PC port's own. The game's own HUD text has only capitals and digits, so
text in any letters is drawn here in B3313 Extended Multiplayer's font (its `TrollEngine/Multiplayer/font.txt`, 0BSD,
the same owner's as this fork's own code): each glyph up to 5 pixels wide and 10 high, drawn as `#` and `.`. The game
is given no texture for it: a glyph is drawn as filled rectangles, one for each run of pixels in a row, so the output
is each glyph's width and its runs.

Usage: gen_lua_font.py <B3313 Extended Multiplayer's TrollEngine/Multiplayer/font.txt>
"""

import sys
from pathlib import Path

OUT = Path(__file__).resolve().parent.parent / "src" / "lua" / "generated" / "font_data.inc"
FIRST, LAST = ord("!"), ord("~")
SPACE_WIDTH = 3


def read_glyphs(font: Path) -> dict[str, list[str]]:
    """Each glyph's rows by its name, as the file draws them."""
    glyphs: dict[str, list[str]] = {}
    rows: list[str] | None = None
    for line in font.read_text(encoding="utf-8").splitlines():
        if line.startswith("glyph "):
            rows = glyphs.setdefault(line.removeprefix("glyph ").strip(), [])
        elif line.startswith(";") or not line.strip():
            if not line.strip():
                rows = None
        elif rows is not None:
            rows.append(line.rstrip())
    return glyphs


def runs_of(rows: list[str]) -> list[tuple[int, int, int]]:
    """A glyph's runs of pixels: (column, row, length)."""
    runs: list[tuple[int, int, int]] = []
    for y, row in enumerate(rows):
        x = 0
        while x < len(row):
            if row[x] != "#":
                x += 1
                continue
            start = x
            while x < len(row) and row[x] == "#":
                x += 1
            runs.append((start, y, x - start))
    return runs


def main() -> None:
    """Write the font's data from the font file named on the command line."""
    if len(sys.argv) != 2:  # noqa: PLR2004
        sys.exit(__doc__)
    glyphs = read_glyphs(Path(sys.argv[1]))
    all_runs: list[tuple[int, int, int]] = []
    table: list[tuple[int, int, int]] = []
    for code in range(FIRST, LAST + 1):
        rows = glyphs.get(chr(code))
        if rows is None:
            sys.exit(f"the font has no glyph for {chr(code)!r}")
        runs = runs_of(rows)
        table.append((max(len(row) for row in rows), len(all_runs), len(runs)))
        all_runs += runs
    lines = [
        "// Written by tools/gen_lua_font.py from B3313 Extended Multiplayer's font: do not edit.",
        f"constexpr int font_first = {FIRST};",
        f"constexpr int font_space_width = {SPACE_WIDTH};",
        "constexpr FontRun font_runs[] = {",
        *(f"    {{ {x}, {y}, {length} }}," for x, y, length in all_runs),
        "};",
        "constexpr FontGlyph font_glyphs[] = {",
        *(f"    {{ {width}, {first}, {count} }}," for width, first, count in table),
        "};",
    ]
    OUT.write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")
    print(f"{OUT.name}: {len(table)} glyphs, {len(all_runs)} runs")


if __name__ == "__main__":
    main()
