"""Write the names of sm64coopdx's Lua API that the game itself does not give: src/lua/generated/compat_data.inc.

tools/gen_lua_api.py describes the game from the decompilation's headers. sm64coopdx's API also has names of its own:
functions of the PC port (`network_player_set_description`, `smlua_text_utils_get_language`), numbers it gives the
game's behaviors (`id_bhvGoomba`) and models (`E_MODEL_GOOMBA`), and enums of its own. A mod that calls a name Lua does
not know stops, so every function of the API is listed here with the kind of value it returns: what this program has
not written is then a function that does nothing and returns nothing of that kind, said once. A behavior's number is
paired with the behavior script's address in the game (syms/sm64.us.datasyms.toml), a model's with the game's own
number for it, and the enums' values are taken as sm64coopdx documents them.

The names and values are read from sm64coopdx's reference pages (docs/lua/functions*.md and constants.md of
github.com/coop-deluxe/sm64coopdx), downloaded into a folder given on the command line; nothing of sm64coopdx's code is
copied.

Usage: gen_lua_compat.py <folder with sm64coopdx's docs/lua pages>
"""

import re
import sys
import tomllib
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
OUT = REPO / "src" / "lua" / "generated" / "compat_data.inc"
API_DATA = REPO / "src" / "lua" / "generated" / "api_data.inc"
DATA_SYMS = REPO / "syms" / "sm64.us.datasyms.toml"

# What a function's documented return type is here: a number, a boolean, a string, or an object or nothing (nil).
RETURN_KINDS = {"integer": "n", "number": "n", "boolean": "b", "string": "s"}


def function_returns(docs: Path) -> dict[str, str]:
    """Each documented function's name and the kind of value it returns."""
    found: dict[str, str] = {}
    for page in sorted(docs.glob("functions*.md")):
        name = ""
        in_returns = False
        for line in page.read_text(encoding="utf-8").splitlines():
            if heading := re.match(r"## \[(\w+)\]", line):
                name, in_returns = heading[1], False
                found.setdefault(name, "o")
            elif line.startswith("### Returns"):
                in_returns = True
            elif line.startswith("###"):
                in_returns = False
            elif in_returns and name and (kind := re.match(r"- `(\w+)`", line)):
                found[name] = RETURN_KINDS.get(kind[1], "o")
                in_returns = False
    return found


def documented_constants(docs: Path) -> dict[str, int]:
    """The constants the constants page gives a plain number for, by name."""
    found: dict[str, int] = {}
    for line in (docs / "constants.md").read_text(encoding="utf-8").splitlines():
        if row := re.match(r"\| (\w+) \| (-?(?:0[xX][0-9a-fA-F]+|\d+)) \|$", line.strip()):
            found[row[1]] = int(row[2], 0)
    return found


def game_constants() -> dict[str, int]:
    """The game's own constants, as tools/gen_lua_api.py wrote them."""
    text = API_DATA.read_text(encoding="utf-8")
    table = text.split("constexpr IntConstant int_constants[]", 1)[1].split("};", 1)[0]
    return {name: int(value, 0) for name, value in re.findall(r'\{"(\w+)", (-?(?:0x[0-9A-Fa-f]+|\d+))', table)}


def behavior_addresses() -> dict[str, int]:
    """Each behavior script's segmented address in the game, by the decompilation's name for it."""
    syms = tomllib.loads(DATA_SYMS.read_text(encoding="utf-8"))
    return {
        symbol["name"]: symbol["vram"]
        for section in syms["section"]
        for symbol in section.get("symbols", section.get("functions", []))
        if symbol["name"].startswith("bhv")
    }


def main() -> None:
    """Read the pages and write the tables."""
    docs = Path(sys.argv[1])
    functions = function_returns(docs)
    constants = documented_constants(docs)
    game = game_constants()
    addresses = behavior_addresses()

    behaviors = {name: value for name, value in constants.items() if name.startswith("id_bhv")}
    models = {name: value for name, value in constants.items() if name.startswith("E_MODEL_")}
    others = {
        name: value
        for name, value in constants.items()
        if name not in behaviors and name not in models and name not in game
    }

    lines = [
        "// Written by tools/gen_lua_compat.py from sm64coopdx's reference pages: do not edit.",
        "",
        "// A function of sm64coopdx's API and what it returns: a number (n), a boolean (b), a string (s), or an",
        "// object or nothing (o).",
        "constexpr CompatFunction compat_functions[] = {",
        *(f"    {{\"{name}\", '{kind}'}}," for name, kind in sorted(functions.items())),
        "};",
        "",
        "// sm64coopdx's number for a behavior, and the behavior script's segmented address in the game (0: the",
        "// game has none by that name).",
        "constexpr CompatBehavior compat_behaviors[] = {",
        *(
            f'    {{"{name}", {value}, 0x{addresses.get(name.removeprefix("id_"), 0):08X}}},'
            for name, value in sorted(behaviors.items())
        ),
        "};",
        "",
        "// sm64coopdx's number for a model, and the game's own (-1: the game has none by that name).",
        "constexpr CompatModel compat_models[] = {",
        *(
            f'    {{"{name}", {value}, {game.get(name.removeprefix("E_"), -1)}}},'
            for name, value in sorted(models.items())
        ),
        "};",
        "",
        "// The constants of sm64coopdx's own enums, which the game's headers do not have.",
        "constexpr IntConstant compat_constants[] = {",
        *(f'    {{"{name}", {value}}},' for name, value in sorted(others.items())),
        "};",
        "",
    ]
    OUT.write_text("\n".join(lines), encoding="utf-8", newline="\n")
    with_address = sum(1 for name in behaviors if name.removeprefix("id_") in addresses)
    with_model = sum(1 for name in models if name.removeprefix("E_") in game)
    print(f"{len(functions)} functions, {len(behaviors)} behaviors ({with_address} in the game),")
    print(f"{len(models)} models ({with_model} in the game), {len(others)} other constants")


if __name__ == "__main__":
    main()
