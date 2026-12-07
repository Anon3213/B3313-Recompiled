r"""Write the tables the Lua layer binds the game by: its structs, functions and constants as the N64 lays them out.

Lua mods name what they touch (`m.pos`, `o.oAction`, `set_mario_action`, `ACT_IDLE`), and the runtime reads and
writes the game's big-endian RDRAM, so it needs each name's offset, size and kind as the console has them. Those
come from the Super Mario 64 decompilation's US headers in lib/sm64, read by clang for a MIPS target, which knows
the console's sizes and alignment though it cannot build for it:

- the headers' AST (JSON) gives the structs' fields, the functions' prototypes and the enums;
- every number (an offset, a size, a constant's value) is then evaluated by clang itself, from a second translation
  unit whose enumerators are `__builtin_offsetof`, `sizeof` and each constant's own expansion (an enumerator holds
  only an integer, so a float constant is read here from its literal and held to what clang makes of it);
- object fields (`oPosX` and the rest) are the macros of include/object_fields.h, each an element of `rawData`,
  placed by `__builtin_offsetof(struct Object, oPosX)`.

The output, src/lua/generated/api_data.inc, is included by the runtime inside its namespace after the declarations
of `Kind`, `FieldInfo`, `TypeInfo`, `ArgInfo`, `FunctionInfo`, `IntConstant` and `FloatConstant`. Every table is
sorted by name in byte order, for binary search, and a `type` number is an index into the sorted `types`.

Run from the repository's root: python tools/gen_lua_api.py
clang is found in the LLVM_BIN environment variable's folder, else C:\Program Files\LLVM\bin.
"""

from __future__ import annotations

import ast
import json
import operator
import os
import re
import subprocess
import sys
import tempfile
from collections import Counter
from dataclasses import dataclass, field
from pathlib import Path
from typing import TYPE_CHECKING, Any

if TYPE_CHECKING:
    from collections.abc import Callable

ROOT = Path(__file__).resolve().parent.parent
DECOMP = ROOT / "lib" / "sm64"
OUTPUT = ROOT / "src" / "lua" / "generated" / "api_data.inc"
DEFAULT_LLVM_BIN = Path(r"C:\Program Files\LLVM\bin")

INCLUDE_DIRS = ["include", "include/libc", "src", "."]
# The decomp's build for the US console. macros.h refuses any compiler but IDO without NON_MATCHING and AVOID_UB;
# neither changes a layout (AVOID_UB turns BAD_RETURN functions' return types to void).
DEFINES = ["VERSION_US", "TARGET_N64", "_LANGUAGE_C", "F3D_OLD", "NON_MATCHING=1", "AVOID_UB=1"]
CLANG_TARGET = "mips-unknown-linux-gnu"

GAME = "src/game/"
ENGINE = "src/engine/"
# Headers whose functions are bound.
FUNCTION_HEADERS = [
    *(
        f"{GAME}{name}.h"
        for name in [
            "mario",
            "mario_step",
            "mario_actions_airborne",
            "mario_actions_automatic",
            "mario_actions_cutscene",
            "mario_actions_moving",
            "mario_actions_object",
            "mario_actions_stationary",
            "mario_actions_submerged",
            "interaction",
            "object_helpers",
            "obj_behaviors",
            "obj_behaviors_2",
            "behavior_actions",
            "object_list_processor",
            "spawn_object",
            "spawn_sound",
            "camera",
            "level_update",
            "area",
            "save_file",
            "sound_init",
            "print",
            "hud",
            "ingame_menu",
            "game_init",
            "memory",
            "rumble_init",
            "platform_displacement",
            "object_collision",
            "mario_misc",
            "envfx_snow",
            "paintings",
            "debug",
        ]
    ),
    *(
        f"{ENGINE}{name}.h"
        for name in ["math_util", "surface_collision", "surface_load", "behavior_script", "graph_node", "level_script"]
    ),
    "src/audio/external.h",
]
# Headers whose object-like macros and enumerators are constants. The preset names' enums are special_presets.h
# and macro_presets.h in this checkout of the decomp.
CONSTANT_HEADERS = [
    *(
        f"include/{name}.h"
        for name in [
            "sm64",
            "object_constants",
            "model_ids",
            "level_table",
            "course_table",
            "surface_terrains",
            "seq_ids",
            "dialog_ids",
            "special_presets",
            "macro_presets",
            "mario_animation_ids",
            "mario_geo_switch_case_ids",
            "sounds",
            "PR/os_cont",
            "geo_commands",
        ]
    ),
    *(
        f"{GAME}{name}.h"
        for name in [
            "interaction",
            "camera",
            "area",
            "level_update",
            "object_list_processor",
            "save_file",
            "mario_step",
        ]
    ),
    f"{ENGINE}surface_collision.h",
    f"{ENGINE}graph_node.h",
    "src/audio/external.h",
]
# Headers whose global variables' struct types are described.
GLOBAL_HEADERS = [GAME + "level_update.h", GAME + "area.h"]
OBJECT_FIELDS_HEADER = "include/object_fields.h"
# Included first, for the types every header assumes; their own functions and constants are not bound.
PRELUDE = ["ultra64.h", "types.h", "object_fields.h"]

ROOT_STRUCTS = [
    "MarioState",
    "Object",
    "ObjectNode",
    "Controller",
    "Area",
    "Camera",
    "LakituState",
    "PlayerCameraState",
    "Surface",
    "MarioBodyState",
    "DmaHandlerList",  # older decomps' MarioAnimation, Mario's animation DMA state
    "Animation",
    "AnimInfo",
    "GraphNode",
    "GraphNodeObject",
    "SpawnInfo",
    "ObjectWarpNode",
    "WarpNode",
    "InstantWarp",
    "WarpDest",
    "HudDisplay",
    "SaveFile",
    "SaveBuffer",
    "FloorGeometry",
    "WallCollisionData",
    "ObjectHitbox",
    "SoundState",
    "Waypoint",
    "ChainSegment",
    "CameraFOVStatus",
    "CutsceneSplinePoint",
    "ModeTransitionInfo",
    "LinearTransitionPoint",
]

# The three vector typedefs, described as structs of x, y and z: their element kind and size.
VECTORS = {"Vec3f": ("F32", 4), "Vec3s": ("S16", 2), "Vec3i": ("S32", 4)}

# C's arithmetic types by their words in any order, as the MIPS o32 ABI sizes them ("char" is signed there).
SCALARS = {
    frozenset({"char"}): "S8",
    frozenset({"signed", "char"}): "S8",
    frozenset({"unsigned", "char"}): "U8",
    frozenset({"short"}): "S16",
    frozenset({"short", "int"}): "S16",
    frozenset({"signed", "short"}): "S16",
    frozenset({"signed", "short", "int"}): "S16",
    frozenset({"unsigned", "short"}): "U16",
    frozenset({"unsigned", "short", "int"}): "U16",
    frozenset({"int"}): "S32",
    frozenset({"signed"}): "S32",
    frozenset({"signed", "int"}): "S32",
    frozenset({"unsigned"}): "U32",
    frozenset({"unsigned", "int"}): "U32",
    frozenset({"long"}): "S32",
    frozenset({"long", "int"}): "S32",
    frozenset({"signed", "long"}): "S32",
    frozenset({"unsigned", "long"}): "U32",
    frozenset({"unsigned", "long", "int"}): "U32",
    frozenset({"long long"}): "S64",
    frozenset({"long long", "int"}): "S64",
    frozenset({"signed", "long long"}): "S64",
    frozenset({"signed", "long long", "int"}): "S64",
    frozenset({"unsigned", "long long"}): "U64",
    frozenset({"unsigned", "long long", "int"}): "U64",
    frozenset({"float"}): "F32",
    frozenset({"double"}): "F64",
    frozenset({"_Bool"}): "Bool",
}
QUALIFIERS = {"const", "volatile", "restrict", "__restrict"}

# What each object_fields.h macro holds in its element of rawData.
OBJECT_FIELD_KINDS = {
    "U32": ("U32", None),
    "S32": ("S32", None),
    "S16": ("S16", None),
    "F32": ("F32", None),
    "OBJ": ("Pointer", "Object"),
    "SURFACE": ("Pointer", "Surface"),
    "WAYPOINT": ("Pointer", "Waypoint"),
    "CHAIN_SEGMENT": ("Pointer", "ChainSegment"),
    "S16P": ("Opaque", None),
    "S32P": ("Opaque", None),
    "ANIMS": ("Opaque", None),
    "VPTR": ("Opaque", None),
    "CVPTR": ("Opaque", None),
}

MAX_ARGS = 8
# A float constant is read back as its value times this, truncated: exact for the decimal fractions a header writes.
FLOAT_SCALE = 1 << 20
# __builtin_classify_type's classes taken for an integer (int, char, enum, bool) and for a float.
INTEGER_CLASSES = {1, 2, 3, 4}
REAL_CLASS = 8
MAX_EVAL_ROUNDS = 6
# The operators a float constant's expansion may use.
UNARY: dict[type[ast.unaryop], Callable[[float], float]] = {ast.USub: operator.neg, ast.UAdd: operator.pos}
BINARY: dict[type[ast.operator], Callable[[float, float], float]] = {
    ast.Add: operator.add,
    ast.Sub: operator.sub,
    ast.Mult: operator.mul,
    ast.Div: operator.truediv,
}


class GenerateError(Exception):
    """A step that cannot go on: what clang said, or a check that failed."""


# --- Reading the headers' AST ---------------------------------------------------------------------------------------


@dataclass
class Record:
    """A struct or union definition in the headers."""

    id: str
    tag: str  # "struct" or "union"
    name: str | None  # the tag's name, else the typedef's, else None
    members: list[dict[str, Any]]  # FieldDecl nodes, in order
    nested: dict[str, str]  # an anonymous member's type string -> that record's id
    c_name: str | None = None  # how C names the type, for sizeof and offsetof


@dataclass
class Headers:
    """What the headers declare, as the AST has it."""

    records: dict[str, Record] = field(default_factory=dict)  # by AST id
    by_tag: dict[str, str] = field(default_factory=dict)  # "struct Object" -> id
    anonymous: dict[str, str] = field(default_factory=dict)  # "struct (unnamed struct at ...)" -> id
    typedefs: dict[str, str] = field(default_factory=dict)  # name -> underlying type string
    functions: list[tuple[dict[str, Any], Path]] = field(default_factory=list)
    enumerators: list[str] = field(default_factory=list)
    globals: list[dict[str, Any]] = field(default_factory=list)


class FileTracker:
    """The file each AST node is in: clang's JSON names a location's file only where it changes."""

    def __init__(self) -> None:
        """Start before any location."""
        self.current = ""

    def location(self, loc: dict[str, Any]) -> None:
        """Follow one location, a macro's spelling then its expansion, as clang writes them."""
        if "spellingLoc" in loc or "expansionLoc" in loc:
            for key in ("spellingLoc", "expansionLoc"):
                if key in loc:
                    self.location(loc[key])
        elif "file" in loc:
            self.current = loc["file"]

    def walk(self, nodes: list[dict[str, Any]], visit: Callable[[dict[str, Any], str], None]) -> None:
        """Call `visit(node, file)` for each node and its inner nodes, the file being its location's, in order."""
        for node in nodes:
            if "loc" in node:
                self.location(node["loc"])
            file = self.current
            for end in ("begin", "end"):
                if end in node.get("range", {}):
                    self.location(node["range"][end])
            visit(node, file)
            self.walk(node.get("inner", []), visit)


def clang_path() -> Path:
    """The clang executable: in LLVM_BIN if that is set, else in LLVM's usual folder."""
    folder = Path(os.environ["LLVM_BIN"]) if os.environ.get("LLVM_BIN") else DEFAULT_LLVM_BIN
    for name in ("clang.exe", "clang"):
        if (folder / name).is_file():
            return folder / name
    message = f"clang not found in {folder}; set LLVM_BIN to the folder that holds it"
    raise GenerateError(message)


def clang_args(clang: Path) -> list[str]:
    """The command line that has clang read the headers as the US N64 build does."""
    args = [str(clang), f"--target={CLANG_TARGET}", "-nostdinc", "-w", "-ferror-limit=0"]
    args += [f"-I{DECOMP / folder}" for folder in INCLUDE_DIRS]
    args += [f"-D{define}" for define in DEFINES]
    return args


def run_clang(args: list[str]) -> subprocess.CompletedProcess[str]:
    """What clang printed and returned, its output as text."""
    return subprocess.run(args, capture_output=True, text=True, encoding="utf-8", errors="replace", check=False)


def header_text() -> str:
    """The translation unit that includes every header read."""
    names = PRELUDE + [h.removeprefix("include/").removeprefix("src/") for h in CONSTANT_HEADERS + FUNCTION_HEADERS]
    seen: list[str] = []
    for name in names:
        if name not in seen:
            seen.append(name)
    return "".join(f'#include "{name}"\n' for name in seen)


def same_file(path: str, wanted: set[Path]) -> Path | None:
    """`path` resolved, if it is one of `wanted`."""
    if not path:
        return None
    resolved = Path(path).resolve()
    return resolved if resolved in wanted else None


def first_decl_id(node: Any) -> str | None:  # noqa: ANN401 (JSON)
    """The id of the first declaration a typedef's type refers to: the record it names."""
    if isinstance(node, dict):
        for key in ("ownedTagDecl", "decl"):
            if isinstance(node.get(key), dict) and "id" in node[key]:
                return node[key]["id"]
        for value in node.values():
            found = first_decl_id(value)
            if found:
                return found
    elif isinstance(node, list):
        for item in node:
            found = first_decl_id(item)
            if found:
                return found
    return None


def read_headers(clang: Path, folder: Path) -> Headers:
    """The records, typedefs, functions, enumerators and globals the headers declare."""
    source = folder / "headers.c"
    source.write_text(header_text(), encoding="utf-8")
    result = run_clang([*clang_args(clang), "-fsyntax-only", "-Xclang", "-ast-dump=json", str(source)])
    if result.returncode != 0:
        message = f"clang could not read the headers:\n{result.stderr}"
        raise GenerateError(message)
    tree = json.loads(result.stdout)

    headers = Headers()
    FileTracker().walk(tree.get("inner", []), HeaderReader(headers).visit)
    return headers


class HeaderReader:
    """Takes what the tables need from each AST node, by the file it is in."""

    def __init__(self, headers: Headers) -> None:
        """Fill `headers`."""
        self.headers = headers
        self.function_files = {(DECOMP / h).resolve() for h in FUNCTION_HEADERS}
        self.enum_files = self.function_files | {(DECOMP / h).resolve() for h in CONSTANT_HEADERS}
        self.global_files = {(DECOMP / h).resolve() for h in GLOBAL_HEADERS}

    def visit(self, node: dict[str, Any], file: str) -> None:
        """Note `node`, which is in `file`, if the tables want it."""
        headers = self.headers
        match node["kind"]:
            case "RecordDecl" if node.get("completeDefinition"):
                add_record(headers, node)
            case "TypedefDecl":
                self.typedef(node)
            case "FunctionDecl":
                path = same_file(file, self.function_files)
                if path is not None:
                    headers.functions.append((node, path))
            case "EnumDecl" if same_file(file, self.enum_files) is not None:
                headers.enumerators += [n["name"] for n in node.get("inner", []) if n["kind"] == "EnumConstantDecl"]
            case "VarDecl" if same_file(file, self.global_files) is not None:
                headers.globals.append(node)

    def typedef(self, node: dict[str, Any]) -> None:
        """Note a typedef, which names its struct if the struct has no tag."""
        self.headers.typedefs[node["name"]] = node["type"]["qualType"]
        record = self.headers.records.get(first_decl_id(node.get("inner")) or "")
        if record is not None and record.name is None:
            record.name = record.c_name = node["name"]
            self.headers.anonymous[node["type"]["qualType"]] = record.id


def add_record(headers: Headers, node: dict[str, Any]) -> None:
    """Note a struct or union definition and the anonymous records defined inside it."""
    record = Record(node["id"], node["tagUsed"], node.get("name"), [], {})
    if record.name:
        record.c_name = f"{record.tag} {record.name}"
        headers.by_tag[record.c_name] = record.id
    last_nested = None
    for child in node.get("inner", []):
        if child["kind"] == "RecordDecl":
            last_nested = child["id"]
        elif child["kind"] == "FieldDecl":
            record.members.append(child)
            type_name = child["type"]["qualType"]
            if last_nested is not None and ("(unnamed" in type_name or "(anonymous" in type_name):
                record.nested[type_name] = last_nested
    headers.records[record.id] = record


# --- Classifying C types --------------------------------------------------------------------------------------------


@dataclass(frozen=True)
class Shape:
    """A C type, as far as the tables care: what it is and what it holds."""

    what: str  # "scalar", "char", "enum", "record", "vector", "pointer", "array", "function", "void", "unknown"
    kind: str = ""  # a scalar's Kind
    ref: str = ""  # a record's id or a vector's name; the unknown text
    inner: Shape | None = None  # what a pointer points to, or an array's element
    count: int = 1


def strip_qualifiers(text: str) -> str:
    """`text` without const, volatile and restrict."""
    return " ".join(word for word in text.replace("*", " * ").split() if word not in QUALIFIERS).replace(" *", "*")


def shape_of(text: str, headers: Headers, local: dict[str, str] | None = None) -> Shape:  # noqa: PLR0911 (one case each)
    """What the type spelled `text` is, typedefs followed."""
    text = text.strip()
    for table in (local or {}, headers.anonymous):
        if text in table:
            return Shape("record", ref=table[text])
    if "(unnamed" in text or "(anonymous" in text:
        cut = text.rfind(")")
        if text[cut + 1 :].strip().startswith("*"):
            return Shape("pointer", inner=shape_of(text[: cut + 1], headers, local))
        return Shape("unknown", ref=text)
    plain = strip_qualifiers(text).replace("*", " *").strip()
    if plain.endswith("*"):
        return Shape("pointer", inner=shape_of(plain[:-1], headers, local))
    if plain.endswith("]") and "(" not in plain:
        cut = plain.rfind("[")
        size = plain[cut + 1 : -1].strip()
        if not size.isdigit():
            return Shape("unknown", ref=text)
        element = shape_of(plain[:cut], headers, local)
        return Shape("array", inner=element, count=int(size))
    if "(" in plain:
        return Shape("function")
    return named_shape(plain, text, headers)


def named_shape(plain: str, text: str, headers: Headers) -> Shape:  # noqa: PLR0911 (one case each)
    """What the type named `plain` (no pointer or array) is."""
    words = plain.replace("long long", "long_long").split()
    if words and words[0] in {"struct", "union"}:
        record = headers.by_tag.get(plain)
        return Shape("record", ref=record) if record else Shape("unknown", ref=text)
    if words and words[0] == "enum":
        return Shape("enum", kind="S32")
    if plain == "void":
        return Shape("void")
    if plain == "char":
        return Shape("char", kind="S8")
    scalar = SCALARS.get(frozenset(word.replace("long_long", "long long") for word in words))
    if scalar:
        return Shape("scalar", kind=scalar)
    if plain in VECTORS:
        return Shape("vector", ref=plain)
    if plain in headers.typedefs:
        return shape_of(headers.typedefs[plain], headers)
    return Shape("unknown", ref=text)


# --- The described types --------------------------------------------------------------------------------------------


@dataclass
class Field:
    """One entry of a type's field table, its offset to be evaluated by clang."""

    name: str
    path: str  # the member designator for __builtin_offsetof
    kind: str
    type: str | None  # the described type's name, for Struct and Pointer
    count: int
    offset: int = -1


@dataclass
class TypeDesc:
    """A described type: a record of the headers, or one of the three vectors."""

    name: str
    c_name: str | None  # None for a vector
    fields: list[Field] = field(default_factory=list)
    size: int = -1


@dataclass
class Skips:
    """What was left out, and why."""

    bitfields: int = 0
    unknown_fields: list[str] = field(default_factory=list)
    clashing_fields: list[str] = field(default_factory=list)
    functions: Counter[str] = field(default_factory=Counter)
    constants: list[str] = field(default_factory=list)


class Describer:
    """Describes the root structs and every struct their fields hold or point to."""

    def __init__(self, headers: Headers, skips: Skips) -> None:
        """Start with only the three vectors described."""
        self.headers = headers
        self.skips = skips
        self.types: dict[str, TypeDesc] = {}
        self.queue: list[str] = []  # the AST ids of records to describe
        for name, (kind, size) in VECTORS.items():
            fields = [Field(axis, "", kind, None, 1, i * size) for i, axis in enumerate("xyz")]
            self.types[name] = TypeDesc(name, None, fields, 3 * size)

    def record_name(self, record_id: str) -> str | None:
        """The name a record is described by, if it is a struct that has one."""
        record = self.headers.records[record_id]
        return record.name if record.tag == "struct" and record.name else None

    def want(self, record_id: str) -> str | None:
        """The name of the record's description, queued if new; None if it cannot be described."""
        name = self.record_name(record_id)
        if name is not None and name not in self.types and record_id not in self.queue:
            self.queue.append(record_id)
        return name

    def add_root(self, tag_name: str) -> None:
        """Describe `struct tag_name`."""
        record_id = self.headers.by_tag.get(f"struct {tag_name}")
        if record_id is None:
            message = f"struct {tag_name} is not defined in the headers read"
            raise GenerateError(message)
        self.want(record_id)

    def run(self) -> dict[str, TypeDesc]:
        """Every described type by name, once the queue is empty."""
        while self.queue:
            record = self.headers.records[self.queue.pop(0)]
            assert record.name is not None  # noqa: S101 (only named structs are queued)
            desc = TypeDesc(record.name, record.c_name)
            self.types[record.name] = desc
            self.add_members(desc, record, "")
        return self.types

    def add_members(self, desc: TypeDesc, record: Record, prefix: str) -> None:
        """Add a record's members to `desc`, those of unions and anonymous structs in its place."""
        for member in record.members:
            if member.get("isBitfield"):
                self.skips.bitfields += 1
                continue
            name = member.get("name", "")
            shape = shape_of(member["type"]["qualType"], self.headers, record.nested)
            if shape.what == "record":
                inner = self.headers.records[shape.ref]
                if inner.tag == "union" or not inner.name:
                    self.add_members(desc, inner, f"{prefix}{name}." if name else prefix)
                    continue
            entry = self.field_entry(shape)
            if entry is None:
                self.skips.unknown_fields.append(f"{desc.name}.{name} ({member['type']['qualType']})")
                continue
            kind, type_name, count = entry
            if any(f.name == name for f in desc.fields):
                self.skips.clashing_fields.append(f"{desc.name}.{name}")
                continue
            desc.fields.append(Field(name, prefix + name, kind, type_name, count))

    def field_entry(self, shape: Shape) -> tuple[str, str | None, int] | None:  # noqa: PLR0911 (one case each)
        """A field's kind, described type and count, or None if the tables cannot hold it."""
        match shape.what:
            case "scalar" | "char" | "enum":
                return shape.kind, None, 1
            case "vector":
                return "Struct", shape.ref, 1
            case "record":
                name = self.want(shape.ref)
                return ("Struct", name, 1) if name else None
            case "pointer":
                return self.pointer_entry(shape)
            case "array":
                assert shape.inner is not None  # noqa: S101 (an array always has an element)
                element = self.field_entry(shape.inner)
                if element is None:
                    return None
                return element[0], element[1], element[2] * shape.count
            case "function":
                return "Opaque", None, 1
        return None

    def pointer_entry(self, shape: Shape, *, describe: bool = True) -> tuple[str, str | None, int]:
        """A pointer's kind: a string, a pointer to a described struct, or an opaque address.

        A field's struct is described if it is not yet; a function's (`describe` false) only if it already is.
        """
        assert shape.inner is not None  # noqa: S101 (a pointer always points to something)
        if shape.inner.what == "char":
            return "String", None, 1
        if shape.inner.what == "record":
            name = self.want(shape.inner.ref) if describe else self.record_name(shape.inner.ref)
            if name and (describe or name in self.types):
                return "Pointer", name, 1
        return "Opaque", None, 1


def add_object_fields(types: dict[str, TypeDesc]) -> int:
    """Add every `o*` name of object_fields.h to Object's fields; how many were added."""
    text = strip_comments((DECOMP / OBJECT_FIELDS_HEADER).read_text(encoding="utf-8"))
    obj = types["Object"]
    added = 0
    for name, flavour in re.findall(r"^\s*#\s*define\s+(o\w+)\s+OBJECT_FIELD_(\w+)\(", text, re.MULTILINE):
        if flavour not in OBJECT_FIELD_KINDS:
            message = f"{name}: OBJECT_FIELD_{flavour} is not a flavour this script knows"
            raise GenerateError(message)
        if any(f.name == name for f in obj.fields):
            continue
        kind, target = OBJECT_FIELD_KINDS[flavour]
        obj.fields.append(Field(name, name, kind, target, 1))
        added += 1
    return added


# --- Functions ------------------------------------------------------------------------------------------------------


@dataclass
class Function:
    """A bound function: its return and arguments as (kind, described type) pairs."""

    name: str
    ret: tuple[str, str | None]
    args: list[tuple[str, str | None]]


def return_text(function_type: str) -> str:
    """The return type of a function type spelled `function_type`: all before its parameters' parentheses."""
    depth = 0
    for at in range(len(function_type) - 1, -1, -1):
        if function_type[at] == ")":
            depth += 1
        elif function_type[at] == "(":
            depth -= 1
            if depth == 0:
                return function_type[:at]
    return function_type


def written_type(param: dict[str, Any], path: Path, sources: dict[Path, bytes]) -> str:
    """A parameter's type as the header writes it: clang gives an array parameter's decayed type alone."""
    if path not in sources:
        sources[path] = path.read_bytes()
    begin = param.get("range", {}).get("begin", {})
    loc = param.get("loc", {})
    if "offset" not in begin or "offset" not in loc or "spellingLoc" in begin:
        return ""
    end = loc["offset"] if param.get("name") else param["range"]["end"]["offset"] + param["range"]["end"]["tokLen"]
    return sources[path][begin["offset"] : end].decode("utf-8", "replace")


def bind_functions(headers: Headers, describer: Describer, skips: Skips) -> list[Function]:
    """The functions of the bound headers the tables can call, the rest counted in `skips`."""
    functions: dict[str, Function] = {}
    seen: set[str] = set()
    sources: dict[Path, bytes] = {}
    for node, path in headers.functions:
        name = node["name"]
        if name in seen:
            continue
        seen.add(name)
        reason = None
        if node.get("storageClass") == "static":
            reason = "static"
        elif node.get("variadic"):
            reason = "variadic"
        params = [n for n in node.get("inner", []) if n["kind"] == "ParmVarDecl"]
        if reason is None and len(params) > MAX_ARGS:
            reason = f"more than {MAX_ARGS} parameters"
        ret = None if reason else return_entry(shape_of(return_text(node["type"]["qualType"]), headers), describer)
        if reason is None and ret is None:
            reason = "return type"
        args: list[tuple[str, str | None]] = []
        for param in params if reason is None else []:
            arg = param_entry(param, written_type(param, path, sources), headers, describer)
            if isinstance(arg, str):
                reason = arg
                break
            args.append(arg)
        if reason is not None:
            skips.functions[reason] += 1
            continue
        assert ret is not None  # noqa: S101 (no reason to skip means the return was classified)
        functions[name] = Function(name, ret, args)
    return [functions[name] for name in sorted(functions)]


def value_entry(shape: Shape, describer: Describer) -> tuple[str, str | None] | None:
    """The kind and described type of a value passed to or from a function; None for one the tables cannot hold."""
    if shape.what in {"scalar", "char", "enum"}:
        return shape.kind, None
    if shape.what == "pointer":
        kind, type_name, _ = describer.pointer_entry(shape, describe=False)
        return kind, type_name
    if shape.what == "function":
        return "Opaque", None  # a function pointer, or a pointer to an array such as Mat4's rows
    return None


def return_entry(shape: Shape, describer: Describer) -> tuple[str, str | None] | None:
    """A return type's kind and described type, or None for one the tables cannot hold."""
    return ("Void", None) if shape.what == "void" else value_entry(shape, describer)


def param_entry(
    param: dict[str, Any], written: str, headers: Headers, describer: Describer
) -> tuple[str, str | None] | str:
    """A parameter's kind and described type, or why its function is skipped.

    A vector parameter is a pointer to it, though clang gives only the decayed `f32 *`: `written` is the header's
    own text of the parameter.
    """
    vectors = [word for word in re.findall(r"\w+", written) if word in VECTORS]
    if vectors and "*" not in written:
        return "Pointer", vectors[0]
    shape = shape_of(param["type"]["qualType"], headers)
    entry = value_entry(shape, describer)
    if entry is not None:
        return entry
    return "struct passed by value" if shape.what == "record" else "parameter type"


# --- Constants ------------------------------------------------------------------------------------------------------


def strip_comments(text: str) -> str:
    """C source without its comments, lines kept."""
    text = re.sub(r"/\*.*?\*/", lambda m: "\n" * m.group(0).count("\n"), text, flags=re.DOTALL)
    return re.sub(r"//[^\n]*", "", text)


def macro_names() -> list[str]:
    """The object-like macros the constant headers define, in any branch of their conditions."""
    names: list[str] = []
    for header in CONSTANT_HEADERS:
        text = strip_comments((DECOMP / header).read_text(encoding="utf-8"))
        for name, paren in re.findall(r"^\s*#\s*define\s+([A-Za-z_]\w*)(\(?)", text, re.MULTILINE):
            if not paren and not name.startswith("_") and name not in names:
                names.append(name)
    return names


def expand(clang: Path, folder: Path, names: list[str]) -> dict[str, str]:
    """Each name's text once the preprocessor has expanded it, as the US build defines it."""
    probe = folder / "probe.c"
    lines = [f"__mp_probe_{i} {name} __mp_probe_end" for i, name in enumerate(names)]
    probe.write_text(header_text() + "\n".join(lines) + "\n", encoding="utf-8")
    result = run_clang([*clang_args(clang), "-E", "-P", str(probe)])
    if result.returncode != 0:
        message = f"clang could not preprocess the constants:\n{result.stderr}"
        raise GenerateError(message)
    found = dict(re.findall(r"__mp_probe_(\d+) (.*?) __mp_probe_end", result.stdout))
    return {name: found[str(i)].strip() for i, name in enumerate(names) if str(i) in found}


@dataclass
class Evaluation:
    """Expressions for clang to evaluate as enumerators; each one's value, or None if clang refused it."""

    expressions: list[tuple[str, str]] = field(default_factory=list)  # (key, expression)
    values: dict[str, int | None] = field(default_factory=dict)

    def add(self, key: str, expression: str) -> None:
        """Ask for `expression`'s value under `key`."""
        self.expressions.append((key, expression))


def evaluate(clang: Path, folder: Path, evaluation: Evaluation) -> None:
    """Fill `evaluation.values`, dropping each expression clang refuses until the rest evaluate."""
    alive = list(range(len(evaluation.expressions)))
    for _ in range(MAX_EVAL_ROUNDS):
        source = folder / "values.c"
        prefix = header_text() + "enum __mp_values {\n"
        first_line = prefix.count("\n") + 1
        body = [f"__mp_v{i} = ({evaluation.expressions[i][1]}),\n" for i in alive]
        source.write_text(prefix + "".join(body) + "__mp_values_end };\n", encoding="utf-8")
        dump = ["-Xclang", "-ast-dump=json", "-Xclang", "-ast-dump-filter", "-Xclang", "__mp_values"]
        result = run_clang([*clang_args(clang), "-fsyntax-only", *dump, str(source)])
        bad_lines = {int(n) for n in re.findall(r"values\.c:(\d+):\d+: (?:fatal )?error", result.stderr)}
        if result.returncode == 0:
            read_values(result.stdout, evaluation, alive)
            return
        if not bad_lines:
            message = f"clang failed on the values:\n{result.stderr}"
            raise GenerateError(message)
        refused = {alive[line - first_line] for line in bad_lines if 0 <= line - first_line < len(alive)}
        if not refused:
            message = f"clang's errors are outside the values:\n{result.stderr}"
            raise GenerateError(message)
        for i in refused:
            evaluation.values[evaluation.expressions[i][0]] = None
        alive = [i for i in alive if i not in refused]
    message = "clang kept refusing values after several rounds"
    raise GenerateError(message)


def read_values(dump: str, evaluation: Evaluation, alive: list[int]) -> None:
    """Take each enumerator's value from the filtered AST dump of the values."""
    decoder = json.JSONDecoder()
    values: dict[str, int] = {}
    at = 0
    while True:
        start = dump.find("{", at)
        if start < 0:
            break
        node, at = decoder.raw_decode(dump, start)
        for constant in node.get("inner", []):
            value = constant_value(constant)
            if constant.get("kind") == "EnumConstantDecl" and value is not None:
                values[constant["name"]] = value
    for i in alive:
        key = evaluation.expressions[i][0]
        evaluation.values[key] = values.get(f"__mp_v{i}")


def constant_value(node: dict[str, Any]) -> int | None:
    """The value of the first ConstantExpr in `node`: an enumerator's initializer, before its conversion."""
    for inner in node.get("inner", []):
        if inner.get("kind") == "ConstantExpr" and "value" in inner:
            return int(inner["value"])
        found = constant_value(inner)
        if found is not None:
            return found
    return None


def float_value(text: str) -> float | None:
    """A float constant's value from its expansion, if it is only literals and arithmetic; else None."""
    cleaned = re.sub(r"\(\s*(?:f32|f64|float|double)\s*\)", "", text)
    cleaned = re.sub(r"(\d(?:[\d.]*)(?:[eE][+-]?\d+)?)[fFlL]\b", r"\1", cleaned)
    try:
        tree = ast.parse(cleaned, mode="eval")
    except SyntaxError:
        return None
    if not any(isinstance(n, ast.Constant) and isinstance(n.value, float) for n in ast.walk(tree)):
        return None  # all integers: C's division would differ from this one
    try:
        return arithmetic(tree.body)
    except (ValueError, ZeroDivisionError):
        return None


def arithmetic(node: ast.expr) -> float:
    """The value of an expression of number literals, + - * / and parentheses.

    Raises ValueError for anything else, and ZeroDivisionError.
    """
    if isinstance(node, ast.Constant) and type(node.value) in {int, float}:
        return float(node.value)
    if isinstance(node, ast.UnaryOp) and type(node.op) in UNARY:
        return UNARY[type(node.op)](arithmetic(node.operand))
    if isinstance(node, ast.BinOp) and type(node.op) in BINARY:
        return BINARY[type(node.op)](arithmetic(node.left), arithmetic(node.right))
    message = f"not plain arithmetic: {ast.dump(node)}"
    raise ValueError(message)


# --- Writing --------------------------------------------------------------------------------------------------------


def c_string(text: str) -> str:
    """`text` as a C string literal."""
    return '"' + text.replace("\\", "\\\\").replace('"', '\\"') + '"'


def write_tables(tables: Tables) -> str:
    """The generated file's text."""
    types, ints, floats = tables.types, tables.ints, tables.floats
    names = sorted(types)
    index = {name: i for i, name in enumerate(names)}
    lines = ["// Generated by tools/gen_lua_api.py from lib/sm64's US headers: do not edit.", ""]
    for name in names:
        desc = types[name]
        lines.append(f"constexpr FieldInfo fields_{name}[] = {{")
        for f in sorted(desc.fields, key=lambda f: f.name):
            target = index[f.type] if f.type else 0
            lines.append(f"    {{{c_string(f.name)}, 0x{f.offset:X}, Kind::{f.kind}, {target}, {f.count}}},")
        lines += ["};", ""]
    lines.append("constexpr TypeInfo types[] = {")
    lines += [f"    {{{c_string(n)}, 0x{types[n].size:X}, fields_{n}, {len(types[n].fields)}}}," for n in names]
    lines += ["};", "", "constexpr FunctionInfo functions[] = {"]

    def arg(kind: str, type_name: str | None) -> str:
        return f"{{Kind::{kind}, {index[type_name] if type_name else 0}}}"

    for fn in tables.functions:
        args = ", ".join(arg(*a) for a in fn.args)
        lines.append(f"    {{{c_string(fn.name)}, {arg(*fn.ret)}, {len(fn.args)}, {{{args}}}}},")
    lines += ["};", "", "constexpr IntConstant int_constants[] = {"]
    lines += [f"    {{{c_string(n)}, {int_literal(ints[n])}}}," for n in sorted(ints)]
    lines += ["};", "", "constexpr FloatConstant float_constants[] = {"]
    lines += [f"    {{{c_string(n)}, {floats[n]!r}}}," for n in sorted(floats)]
    lines += ["};", ""]
    return "\n".join(lines)


def int_literal(value: int) -> str:
    """An int64_t literal C++ reads as `value`: the most negative one cannot be written as a literal."""
    if value == -(1 << 63):
        return "INT64_MIN"
    return f"{value}LL" if abs(value) > 0x7FFFFFFF else str(value)  # noqa: PLR2004 (int's range)


# --- Checks ---------------------------------------------------------------------------------------------------------

EXPECTED_SIZES = {"Object": 0x260, "MarioState": 0xC8}
EXPECTED_OFFSETS = {
    # This decomp names oBehParams oBhvParams, at 0x188; 0x144 is oBhvParams2ndByte.
    "Object": {
        "rawData": 0x88,
        "oPosX": 0xA0,
        "oAction": 0x14C,
        "oBhvParams2ndByte": 0x144,
        "oBhvParams": 0x188,
        "oInteractType": 0x130,
    },
    "MarioState": {
        "action": 0x0C,
        "pos": 0x3C,
        "vel": 0x48,
        "forwardVel": 0x54,
        "health": 0xAE,
        "marioObj": 0x88,
        "controller": 0x9C,
        "area": 0x90,
        "numCoins": 0xA8,
        "numStars": 0xAA,
    },
}
EXPECTED_FUNCTIONS = [
    "set_mario_action",
    "play_sound",
    "spawn_object",
    "find_floor",
    "obj_mark_for_deletion",
    "cur_obj_scale",
    "set_mario_animation",
    "perform_air_step",
]
EXPECTED_CONSTANTS = {
    "ACT_IDLE": 0x0C400201,
    "INPUT_A_PRESSED": 0x0002,
    "A_BUTTON": 0x8000,
    "OBJ_LIST_PLAYER": 0,
    "LEVEL_CASTLE_GROUNDS": 16,
    "MODEL_NONE": 0,
}


def check(
    types: dict[str, TypeDesc], raw_data_offset: int, functions: list[Function], ints: dict[str, int]
) -> list[str]:
    """What differs from what the runtime relies on; printed as it is checked."""
    failures = []

    def expect(what: str, got: int | None, want: int) -> None:
        ok = got == want
        shown = "missing" if got is None else f"0x{got:X}"
        print(f"  {'ok  ' if ok else 'FAIL'} {what}: {shown}, expected 0x{want:X}")
        if not ok:
            failures.append(what)

    for name, size in EXPECTED_SIZES.items():
        expect(f"sizeof({name})", types[name].size, size)
    for name, offsets in EXPECTED_OFFSETS.items():
        by_name = {f.name: f.offset for f in types[name].fields}
        for member, offset in offsets.items():
            got = raw_data_offset if member == "rawData" else by_name.get(member)
            expect(f"{name}.{member}", got, offset)
    bound = {fn.name for fn in functions}
    for name in EXPECTED_FUNCTIONS:
        ok = name in bound
        print(f"  {'ok  ' if ok else 'FAIL'} function {name}")
        if not ok:
            failures.append(name)
    for name, value in EXPECTED_CONSTANTS.items():
        expect(name, ints.get(name), value)
    mario_sounds = sorted(n for n in ints if n.startswith("SOUND_MARIO_"))
    print(f"  {'ok  ' if mario_sounds else 'FAIL'} SOUND_MARIO_* constants: {len(mario_sounds)}")
    if not mario_sounds:
        failures.append("SOUND_MARIO_*")
    return failures


# --- The whole run --------------------------------------------------------------------------------------------------


@dataclass
class Tables:
    """Everything the generated file holds, and what was left out of it."""

    types: dict[str, TypeDesc]
    object_fields: int
    functions: list[Function]
    ints: dict[str, int]
    floats: dict[str, float]
    skips: Skips


def describe_types(headers: Headers, skips: Skips) -> Describer:
    """The describer, once it has described the root structs, the bound globals' and all they lead to."""
    describer = Describer(headers, skips)
    for name in ROOT_STRUCTS:
        describer.add_root(name)
    for var in headers.globals:
        shape = shape_of(var["type"]["qualType"], headers)
        while shape.inner is not None and shape.what in {"pointer", "array"}:
            shape = shape.inner
        if shape.what == "record":
            describer.want(shape.ref)
    describer.run()
    return describer


def ask_numbers(types: dict[str, TypeDesc], expansions: dict[str, str]) -> Evaluation:
    """The sizes, offsets and constants' values for clang to evaluate."""
    evaluation = Evaluation()
    for desc in types.values():
        if desc.c_name is None:
            continue
        evaluation.add(f"size {desc.name}", f"sizeof({desc.c_name})")
        for f in desc.fields:
            evaluation.add(f"offset {desc.name} {f.name}", f"__builtin_offsetof({desc.c_name}, {f.path})")
    evaluation.add("offset rawData", "__builtin_offsetof(struct Object, rawData)")
    for name, text in expansions.items():
        evaluation.add(f"class {name}", f"__builtin_classify_type({text})")
        evaluation.add(f"int {name}", f"(long long)({text})")
        evaluation.add(f"scaled {name}", f"(long long)(({text}) * {FLOAT_SCALE}.0)")
    return evaluation


def place_fields(types: dict[str, TypeDesc], values: dict[str, int | None]) -> None:
    """Give each described record its size and each field its offset, as clang evaluated them."""
    for desc in types.values():
        if desc.c_name is None:
            continue
        desc.size = need(values, f"size {desc.name}")
        for f in desc.fields:
            f.offset = need(values, f"offset {desc.name} {f.name}")


def generate(clang: Path, folder: Path) -> None:
    """Read the headers, evaluate every number, check, and write the tables."""
    headers = read_headers(clang, folder)
    skips = Skips()
    describer = describe_types(headers, skips)
    types = describer.types
    object_fields = add_object_fields(types)
    functions = bind_functions(headers, describer, skips)

    constant_names = macro_names()
    constant_names += [n for n in headers.enumerators if n not in constant_names and not n.startswith("_")]
    expansions = expand(clang, folder, constant_names)
    evaluation = ask_numbers(types, expansions)
    evaluate(clang, folder, evaluation)
    place_fields(types, evaluation.values)
    ints, floats = sort_constants(constant_names, expansions, evaluation.values, skips)

    print("Checks:")
    failures = check(types, need(evaluation.values, "offset rawData"), functions, ints)
    tables = Tables(types, object_fields, functions, ints, floats, skips)
    OUTPUT.parent.mkdir(parents=True, exist_ok=True)
    OUTPUT.write_bytes(write_tables(tables).encode("utf-8"))
    report(tables)
    if failures:
        message = f"{len(failures)} check(s) failed: {', '.join(failures)} (the file was written to look at)"
        raise GenerateError(message)


def need(values: dict[str, int | None], key: str) -> int:
    """The value clang gave for `key`, which every described layout must have."""
    value = values.get(key)
    if value is None:
        message = f"clang could not evaluate {key}"
        raise GenerateError(message)
    return value


def sort_constants(
    names: list[str], expansions: dict[str, str], values: dict[str, int | None], skips: Skips
) -> tuple[dict[str, int], dict[str, float]]:
    """The constants clang evaluated, integers and floats apart; the others noted in `skips`."""
    ints: dict[str, int] = {}
    floats: dict[str, float] = {}
    for name in names:
        text = expansions.get(name, "")
        kind = values.get(f"class {name}")
        whole = values.get(f"int {name}")
        if kind in INTEGER_CLASSES and whole is not None:
            # A flag written `(1 << 31)` is an int and so negative in C; the game reads it as a u32's bit, and
            # sm64coopdx's mods as 0x80000000.
            if -(1 << 31) <= whole < 0 and "<<" in text:
                whole += 1 << 32
            ints[name] = whole
        elif kind == REAL_CLASS and whole is not None:
            value = float_value(text)
            scaled = values.get(f"scaled {name}")
            if value is not None and scaled == int(value * FLOAT_SCALE) and whole == int(value):
                floats[name] = value
            else:
                skips.constants.append(f"{name} (float clang and this script read differently)")
        else:
            skips.constants.append(name)
    return ints, floats


def report(tables: Tables) -> None:
    """Print what was written and what was left out."""
    types, functions, skips = tables.types, tables.functions, tables.skips
    print(f"Wrote {OUTPUT.relative_to(ROOT).as_posix()} ({OUTPUT.stat().st_size} bytes)")
    total_fields = sum(len(t.fields) for t in types.values())
    print(f"  types: {len(types)}, fields: {total_fields} ({tables.object_fields} of them Object's o* fields)")
    print(f"  functions bound: {len(functions)}, skipped: {sum(skips.functions.values())}")
    for reason, count in sorted(skips.functions.items()):
        print(f"    {reason}: {count}")
    print(f"  constants: {len(tables.ints)} integer, {len(tables.floats)} float")
    print(f"  fields skipped: {skips.bitfields} bitfields, {len(skips.unknown_fields)} of a type not held")
    for name in skips.unknown_fields:
        print(f"    {name}")
    for name in skips.clashing_fields:
        print(f"    {name} (a union member's name taken already)")
    print(f"  macros and enumerators that are not number constants: {len(skips.constants)}")
    print(f"    {', '.join(skips.constants)}")


def main() -> int:
    """Run the generator; the exit status."""
    try:
        clang = clang_path()
        with tempfile.TemporaryDirectory(prefix="gen_lua_api_") as folder:
            generate(clang, Path(folder))
    except GenerateError as error:
        print(f"gen_lua_api: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
