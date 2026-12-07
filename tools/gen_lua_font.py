"""Write the font Lua mods' text is drawn in: src/lua/generated/font_data.inc.

sm64coopdx draws a mod's text in fonts of the PC port's own. The game's own HUD text has only capitals and digits, so
text in any letters is drawn here in B3313 Extended Multiplayer's font (its `TrollEngine/Multiplayer/font.txt`, 0BSD,
the same owner's as this fork's own code): each glyph up to 5 pixels wide and 10 high, drawn as `#` and `.`. The game
is given no texture for it: a glyph is drawn as filled rectangles, so the output is each glyph's width and its
rectangles: a run of pixels in a row, taken together with the same run in the rows under it.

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


def rectangles_of(rows: list[str]) -> list[tuple[int, int, int, int]]:
    """A glyph's pixels as rectangles: (column, row, width, height)."""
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
    # A run right under the same run is one rectangle with it: an upright stroke is then one rectangle, not a row each.
    rectangles: list[tuple[int, int, int, int]] = []
    left = set(runs)
    for x, y, width in runs:
        if (x, y, width) not in left:
            continue
        height = 0
        while (x, y + height, width) in left:
            left.remove((x, y + height, width))
            height += 1
        rectangles.append((x, y, width, height))
    return rectangles


def main() -> None:
    """Write the font's data from the font file named on the command line."""
    if len(sys.argv) != 2:  # noqa: PLR2004
        sys.exit(__doc__)
    glyphs = read_glyphs(Path(sys.argv[1]))
    all_runs: list[tuple[int, int, int, int]] = []
    table: list[tuple[int, int, int]] = []
    for code in range(FIRST, LAST + 1):
        rows = glyphs.get(chr(code))
        if rows is None:
            sys.exit(f"the font has no glyph for {chr(code)!r}")
        runs = rectangles_of(rows)
        table.append((max(len(row) for row in rows), len(all_runs), len(runs)))
        all_runs += runs
    lines = [
        "// Written by tools/gen_lua_font.py from B3313 Extended Multiplayer's font: do not edit.",
        f"constexpr int font_first = {FIRST};",
        f"constexpr int font_space_width = {SPACE_WIDTH};",
        "constexpr FontRun font_runs[] = {",
        *(f"    {{ {x}, {y}, {width}, {height} }}," for x, y, width, height in all_runs),
        "};",
        "constexpr FontGlyph font_glyphs[] = {",
        *(f"    {{ {width}, {first}, {count} }}," for width, first, count in table),
        "};",
    ]
    OUT.write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")
    print(f"{OUT.name}: {len(table)} glyphs, {len(all_runs)} rectangles")


if __name__ == "__main__":
    main()
