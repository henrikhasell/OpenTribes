#!/usr/bin/env python3
"""Regenerate the engine-derived tables in t2.lua.

Two blocks, each between its own GENERATED markers in t2.lua:

  TABLES   the Huffman frequencies (bitStream.cpp, csm_charFreqs), the net
           class names and widths (netClassTableTribes2.h), and which end may
           send each event (the macro that declares its class).
  LAYOUTS  the node layouts the engine walks to read ghosts, events, packet data
           and datablocks (t2*Tables*.h, which t2Layout.cpp includes).

These are the wire format. Typing them in by hand would let them drift from the
engine, so this script copies them out. `--check` exits 1 when t2.lua is stale,
and run.lua runs it, so a change in the engine that t2.lua has not followed fails
the tests.

    python3 tools/wireshark/gen_tables.py           # rewrite both blocks
    python3 tools/wireshark/gen_tables.py --check   # exit 1 if either is stale
"""

import argparse
import pathlib
import re
import sys

HERE = pathlib.Path(__file__).resolve().parent
ROOT = HERE.parents[1]
BITSTREAM = ROOT / "Engine/source/core/stream/bitStream.cpp"
CLASSES = ROOT / "Engine/source/console/netClassTableTribes2.h"
TABLES_DIR = ROOT / "Engine/source/T3D/gameBase"
DISSECTOR = HERE / "t2.lua"

TABLES_BEGIN = "-- BEGIN GENERATED (tools/wireshark/gen_tables.py -- do not edit)"
TABLES_END = "-- END GENERATED"
LAYOUTS_BEGIN = "-- BEGIN GENERATED LAYOUTS (tools/wireshark/gen_tables.py -- do not edit)"
LAYOUTS_END = "-- END GENERATED LAYOUTS"

# Each registry is a T2DataBlockLayout array: { name, nodes, count, select, root }.
REGISTRIES = {
    "ghost": ("t2GhostTablesRecovered.h", "sT2GhostsRecovered"),
    "event_recovered": ("t2EventTablesRecovered.h", "sT2EventsRecovered"),
    "event": ("t2EventTables.h", "sT2Events"),
    "packet_recovered": ("t2PacketDataTablesRecovered.h", "sT2PacketDataRecovered"),
    "packet": ("t2PacketDataTables.h", "sT2PacketData"),
    "datablock": ("t2DataBlockTables.h", "sT2DataBlocks"),
}
TABLE_FILES = sorted({file for file, _ in REGISTRIES.values()})


def fail(message):
    sys.exit(f"gen_tables: {message}")


# -- TABLES -------------------------------------------------------------------

def huffman_frequencies(text):
    # The table is the only "= {" array of 256 entries in the file.
    match = re.search(r"csm_charFreqs\[256\]\s*=\s*\{(.*?)\};", text, re.S)
    if not match:
        fail("csm_charFreqs not found in bitStream.cpp")
    values = [int(v) for v in re.findall(r"\d+", match.group(1))]
    if len(values) != 256:
        fail(f"csm_charFreqs has {len(values)} entries, want 256")
    return values


def macro_names(text, macro):
    # A macro runs on through its backslash-continued lines.
    lines = text.splitlines()
    start = next((i for i, l in enumerate(lines) if l.startswith(f"#define {macro}(")), None)
    if start is None:
        fail(f"{macro} not found in netClassTableTribes2.h")
    body = []
    for line in lines[start:]:
        body.append(line)
        if not line.rstrip().endswith("\\"):
            break
    return re.findall(r"X\(\s*(\w+)\s*\)", "\n".join(body))


def class_bits(text, name):
    match = re.search(rf"#define\s+{name}\s+(\d+)", text)
    if not match:
        fail(f"{name} not found in netClassTableTribes2.h")
    return int(match.group(1))


# The macro that declares an event class sets the direction its packets may
# take (netConnection.h). IMPLEMENT_EVENT_T2 declares its class through
# IMPLEMENT_CO_NETEVENT_V1, which eventsT2.cpp shows, so it is any direction too.
EVENT_DECLARATION = re.compile(r"IMPLEMENT_CO_(CLIENTEVENT|SERVEREVENT|NETEVENT)(?:_V1)?\(\s*(\w+)")
EVENT_T2_DECLARATION = re.compile(r"IMPLEMENT_EVENT_T2\(\s*(\w+)")
EVENT_DIRECTION_OF = {
    "CLIENTEVENT": "server_to_client",   # NetEventDirServerToClient
    "SERVEREVENT": "client_to_server",   # NetEventDirClientToServer
    "NETEVENT": "any",                   # NetEventDirAny
}


def event_directions(events):
    eventst2 = (ROOT / "Engine/source/T3D/gameBase/eventsT2.cpp").read_text()
    if "IMPLEMENT_CO_NETEVENT_V1(className)" not in eventst2:
        fail("IMPLEMENT_EVENT_T2 no longer declares an any-direction event")
    found = {name: set() for name in events}
    for path in sorted((ROOT / "Engine/source").rglob("*")):
        if path.suffix not in (".cpp", ".h") or not path.is_file():
            continue
        text = path.read_text(errors="replace")
        for kind, name in EVENT_DECLARATION.findall(text):
            if name in found:
                found[name].add(EVENT_DIRECTION_OF[kind])
        for name in EVENT_T2_DECLARATION.findall(text):
            if name in found:
                found[name].add("any")
    directions = {}
    for name in events:
        if len(found[name]) != 1:
            fail(f"event {name} is declared {len(found[name])} times, want once")
        directions[name] = found[name].pop()
    return directions


def lua_list(items, per_line=12):
    rows = []
    for i in range(0, len(items), per_line):
        rows.append("   " + ", ".join(str(x) for x in items[i:i + per_line]) + ",")
    return "\n".join(rows)


def lua_names(names):
    rows = []
    for i in range(0, len(names), 3):
        rows.append("   " + " ".join(f'"{n}",' for n in names[i:i + 3]))
    return "\n".join(rows)


def build_tables():
    bitstream = BITSTREAM.read_text()
    classes = CLASSES.read_text()

    freqs = huffman_frequencies(bitstream)
    objects = macro_names(classes, "NET_CLASS_TABLE_TRIBES2_OBJECTS")
    events = macro_names(classes, "NET_CLASS_TABLE_TRIBES2_EVENTS")
    datablocks = macro_names(classes, "NET_CLASS_TABLE_TRIBES2_DATABLOCKS")
    object_bits = class_bits(classes, "NET_CLASS_TABLE_OBJECT_BITS")
    event_bits = class_bits(classes, "NET_CLASS_TABLE_EVENT_BITS")

    # Ids are indices into these lists, and the wire carries them in the
    # widths above, so the lists must fit.
    if len(objects) > 1 << object_bits or len(events) > 1 << event_bits:
        fail("a class list does not fit its bit width")
    directions = event_directions(events)

    return "\n".join([
        TABLES_BEGIN,
        "-- Huffman frequencies, one per byte value, from bitStream.cpp.",
        "T2.HUFF_FREQS = {",
        lua_list(freqs),
        "}",
        "",
        "-- Class ids are indices into these lists, plus one for Lua.",
        f"T2.OBJECT_BITS = {object_bits}",
        "T2.OBJECT_NAMES = {",
        lua_names(objects),
        "}",
        "",
        f"T2.EVENT_BITS = {event_bits}",
        "T2.EVENT_NAMES = {",
        lua_names(events),
        "}",
        "",
        "-- Which end may send each event, from its declaring macro in the engine. A",
        "-- server reads only the events a client may send, and a client the others.",
        "T2.EVENT_DIRECTIONS = {",
        *[f'   {name} = "{direction}",' for name, direction in directions.items()],
        "}",
        "",
        "-- Datablock layouts are indexed by class id, in this order.",
        "T2.DATABLOCK_NAMES = {",
        lua_names(datablocks),
        "}",
        TABLES_END,
    ])


# -- LAYOUTS ------------------------------------------------------------------

ARRAY = re.compile(
    r"static const (S16|T2DataNode|T2DataBlockLayout)\s+(\w+)\[\]\s*=\s*\{(.*?)\};", re.S)
NODE = re.compile(r"\{\s*(Op\w+)\s*,\s*(-?\d+)\s*,\s*(-?\d+)\s*,\s*(-?\d+)\s*\}")
ENTRY = re.compile(r'\{\s*"([^"]+)"\s*,\s*(\w+)\s*,\s*(\d+)\s*,\s*(\w+|NULL)\s*,\s*(-?\d+)\s*\}')


def strip_comments(text):
    return re.sub(r"//[^\n]*", "", text)


def parse_arrays(text):
    """Return {name: (type, parsed body)} for every table array in the text."""
    arrays = {}
    for kind, name, body in ARRAY.findall(strip_comments(text)):
        if kind == "S16":
            values = [int(v) for v in re.findall(r"-?\d+", body)]
            arrays[name] = ("S16", values)
        elif kind == "T2DataNode":
            nodes = NODE.findall(body)
            if body.count("{") != len(nodes):
                fail(f"{name}: {body.count('{') - len(nodes)} node(s) did not parse")
            arrays[name] = ("T2DataNode", nodes)
        else:
            entries = ENTRY.findall(body)
            if body.count("{") != len(entries):
                fail(f"{name}: {body.count('{') - len(entries)} entr(ies) did not parse")
            arrays[name] = ("T2DataBlockLayout", entries)
    return arrays


def parse_ops(text):
    match = re.search(r"enum T2DataOp\s*\{(.*?)\};", strip_comments(text), re.S)
    if not match:
        fail("enum T2DataOp not found in t2DataBlockTables.h")
    names = re.findall(r"\b(Op\w+)\b", match.group(1))
    if len(set(names)) != len(names):
        fail("duplicate op names in T2DataOp")
    return {name: value for value, name in enumerate(names)}


def check_layout(label, layout, arrays, ops):
    """Check one layout against the bounds the walker relies on.

    For OpSelect and OpReadBr, `a` is a start in the select table, and the
    select entries are the successor nodes; for every other op it is a node.
    """
    nodes = layout["nodes"]
    count = layout["count"]
    if len(nodes) != count:
        fail(f"{label}: {len(nodes)} nodes, registry says {count}")
    if not 0 <= layout["root"] < count:
        fail(f"{label}: root {layout['root']} is outside 0..{count - 1}")
    select = layout["select"]
    if select is not None and any(not 0 <= v < count for v in select):
        fail(f"{label}: a select entry is outside the table")
    for i, (op, bits, a, b) in enumerate(nodes):
        if op not in ops:
            fail(f"{label}: node {i} has unknown op {op}")
        if op == "OpSelect":
            if select is None or a < 0 or a + (1 << bits) > len(select):
                fail(f"{label}: node {i} select range is outside its table")
        elif op == "OpReadBr":
            if select is None or a < 0 or a + 1 >= len(select):
                fail(f"{label}: node {i} branch select range is outside its table")
        elif not -1 <= a < count:
            fail(f"{label}: node {i} next {a} is outside the table")
        # The branch field b is a node for these ops, and a slot (masked to 0..7
        # by the walk) for the rest.
        if op in ("OpFlag", "OpControlObject", "OpInitial", "OpLoop"):
            if not -1 <= b < count:
                fail(f"{label}: node {i} branch {b} is outside the table")
        elif op in ("OpCount", "OpCountBits", "OpWheelCount", "OpReadBr"):
            # The walk keeps the slot as b & 7, so any non-negative b is legal.
            if b < -1:
                fail(f"{label}: node {i} slot {b} is negative")


def build_layouts():
    ops = parse_ops((TABLES_DIR / "t2DataBlockTables.h").read_text())
    op_number = ops

    arrays = {}
    for file in TABLE_FILES:
        found = parse_arrays((TABLES_DIR / file).read_text())
        for name, value in found.items():
            if name in arrays:
                fail(f"array {name} is defined twice")
            arrays[name] = value

    registries = {}
    for key, (file, registry) in REGISTRIES.items():
        if registry not in arrays or arrays[registry][0] != "T2DataBlockLayout":
            fail(f"registry {registry} not found in {file}")
        layouts = []
        for name, node_array, count, select_name, root in arrays[registry][1]:
            if node_array not in arrays or arrays[node_array][0] != "T2DataNode":
                fail(f"{registry}/{name}: node array {node_array} not found")
            select = None
            if select_name != "NULL":
                if select_name not in arrays or arrays[select_name][0] != "S16":
                    fail(f"{registry}/{name}: select array {select_name} not found")
                select = arrays[select_name][1]
            layout = {
                "name": name,
                "root": int(root),
                "count": int(count),
                "nodes": [(op, int(bits), int(a), int(b))
                          for op, bits, a, b in arrays[node_array][1]],
                "select": select,
            }
            check_layout(f"{registry}/{name}", layout, arrays, op_number)
            layout["nodes"] = [(op_number[op], bits, a, b) for op, bits, a, b in layout["nodes"]]
            layouts.append(layout)
        registries[key] = layouts

    # The datablock layouts are indexed by class id, so their order must be the
    # order the net class table names them in.
    # Position is the id. The one name that differs is TSShapeConstructorT2 in
    # the class table and TSShapeConstructor in the registry; the position is
    # what the walk uses, so only the spelling is allowed to differ.
    classes = CLASSES.read_text()
    class_order = macro_names(classes, "NET_CLASS_TABLE_TRIBES2_DATABLOCKS")
    layout_order = [layout["name"] for layout in registries["datablock"]]
    if len(class_order) != len(layout_order):
        fail("datablock layouts and class ids differ in number")
    for i, (cls, layout) in enumerate(zip(class_order, layout_order)):
        if cls != layout and cls != layout + "T2":
            fail(f"datablock layout {i} is {layout}, class id {i} is {cls}")

    return registries, ops


def lua_numbers(values, indent, per_line=24):
    rows = []
    for i in range(0, len(values), per_line):
        rows.append(indent + ", ".join(str(v) for v in values[i:i + per_line]) + ",")
    return "\n".join(rows)


def lua_layout(layout, indent):
    """One layout as a Lua table, nodes flattened to four numbers each."""
    flat = []
    for op, bits, a, b in layout["nodes"]:
        flat += [op, bits, a, b]
    inner = indent + "   "
    lines = [
        "{",
        f'{inner}name = "{layout["name"]}", root = {layout["root"]}, count = {layout["count"]},',
        f"{inner}nodes = {{",
        lua_numbers(flat, inner + "   "),
        f"{inner}}},",
    ]
    if layout["select"] is not None:
        lines += [
            f"{inner}select = {{",
            lua_numbers(layout["select"], inner + "   "),
            f"{inner}}},",
        ]
    lines.append(indent + "}")
    return "\n".join(lines)


def build_layouts_block():
    registries, ops = build_layouts()
    lines = [
        LAYOUTS_BEGIN,
        "-- Op codes, from the T2DataOp enum in t2DataBlockTables.h.",
        "T2.OP = {",
    ]
    for name, value in ops.items():
        lines.append(f"   {name[2:]} = {value},")
    lines += [
        "}",
        "",
        "-- A layout is a walk over `nodes`: four numbers a node, op, bits, a, b.",
        "-- Ghosts, events and packet data are keyed by name; the datablock layouts",
        "-- are a list indexed by class id.",
        "T2.LAYOUTS = {",
    ]
    for key in ("ghost", "event_recovered", "event", "packet_recovered", "packet"):
        lines.append(f"   {key} = {{")
        for layout in registries[key]:
            lines.append(f'      ["{layout["name"]}"] = {lua_layout(layout, "      ")},')
        lines.append("   },")
    lines.append("}")
    lines.append("")
    lines.append("T2.DATABLOCK_LAYOUTS = {")
    for layout in registries["datablock"]:
        lines.append(f'   [{registries["datablock"].index(layout)}] = {lua_layout(layout, "   ")},')
    lines.append("}")
    lines.append(LAYOUTS_END)
    return "\n".join(lines)


# -- splicing -----------------------------------------------------------------

def splice(lua_text, begin, end, block):
    pattern = re.compile(re.escape(begin) + r".*?" + re.escape(end), re.S)
    if not pattern.search(lua_text):
        fail(f"{DISSECTOR.name} has no {begin.split(' (')[0]} markers")
    return pattern.sub(lambda _: block, lua_text, count=1)


def updated_text(current):
    text = splice(current, TABLES_BEGIN, TABLES_END, build_tables())
    return splice(text, LAYOUTS_BEGIN, LAYOUTS_END, build_layouts_block())


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[1])
    parser.add_argument("--check", action="store_true",
                        help="exit 1 if t2.lua is out of date instead of rewriting it")
    args = parser.parse_args()

    current = DISSECTOR.read_text()
    updated = updated_text(current)
    if args.check:
        if updated != current:
            print("gen_tables: t2.lua is stale; run tools/wireshark/gen_tables.py", file=sys.stderr)
            return 1
        print("gen_tables: t2.lua is up to date")
        return 0
    if updated != current:
        DISSECTOR.write_text(updated)
        print(f"gen_tables: wrote {DISSECTOR}")
    else:
        print("gen_tables: already up to date")
    return 0


if __name__ == "__main__":
    sys.exit(main())
