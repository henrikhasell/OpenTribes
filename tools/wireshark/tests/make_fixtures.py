#!/usr/bin/env python3
"""Make the inputs for run.lua, under tests/out/ (git-ignored).

    synthetic.pcap          handshake and connection packets built by wire.py
    expected.lua            what the dissector must report for each packet in it
    retail/*.pcap           the datagrams of each recording in $TRIBES2_DIR/Classic/recordings,
                            which are retail's own packets (default TRIBES2_DIR is the
                            GameData of the wine install, as in the justfile)
    retail/*.start.bin      each recording's start block, the state its packets are read against
    retail_initial_block.bin, retail_strings.lua
                            the first recording's initial block, and the Huffman strings
                            the Python reference decodes from it at chosen bit offsets

Recordings are game data, so everything built from them stays local.

    python3 tools/wireshark/tests/make_fixtures.py
"""

import os
import pathlib
import random
import sys

HERE = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE.parent))

import rec_packets  # noqa: E402
import wire  # noqa: E402
from wire import BitWriter, huffman  # noqa: E402

OUT = HERE / "out"
DEFAULT_TRIBES2 = pathlib.Path.home() / ".wine/drive_c/Dynamix/Tribes2/GameData"
GHOSTS_STOP = "GameConnection payload not decoded yet"


def lua(value):
    """A Lua literal for a bool, int, or byte string (kept as latin-1 text)."""
    if isinstance(value, bool):
        return "true" if value else "false"
    if isinstance(value, int):
        return str(value)
    out = ['"']
    for ch in value:
        if ch in '\\"':
            out.append("\\" + ch)
        elif 32 <= ord(ch) < 127:
            out.append(ch)
        else:
            out.append("\\%03d" % ord(ch))
    out.append('"')
    return "".join(out)


cases = []  # each: dict(label, data, status, kind, leaves or None)


def add(label, data, kind, status, leaves=None):
    cases.append({"label": label, "data": data, "kind": kind, "status": status, "leaves": leaves})


def handshake(label, writer, leaves, status="complete"):
    """leaves are the fields in order; the trailing-bit padding is added here."""
    data = writer.tobytes()
    pad = len(data) * 8 - len(writer.bits)
    if status == "complete":
        leaves = leaves + [("t2.trailing_bits", pad)]
    add(label, data, "handshake", status, leaves)


# -- Handshake, one of each, as the engine writes them ------------------------

w = wire.challenge_request(0x330004, 7, "")
handshake("ConnectChallengeRequest, no password", w, [
    ("t2.kind", 26), ("t2.proto_version", 0x330004), ("t2.connect_seq", 7),
    ("t2.join_password", ""), ("t2.reserved", False),
])

w = wire.challenge_request(0x330004, 0x1FF, "Secret pass 42", reserved=True)
handshake("ConnectChallengeRequest, with password", w, [
    ("t2.kind", 26), ("t2.proto_version", 0x330004), ("t2.connect_seq", 0x1FF),
    ("t2.join_password", "Secret pass 42"), ("t2.reserved", True),
])

w = wire.challenge_reject(9, "CHR_PASSWORD")
handshake("ConnectChallengeReject", w, [
    ("t2.kind", 28), ("t2.connect_seq", 9), ("t2.reason", "CHR_PASSWORD"),
])

reason = "Server is cycling missions.  Please try to connect in a moment."
w = wire.challenge_reject(12, reason)
handshake("ConnectChallengeReject, long text", w, [
    ("t2.kind", 28), ("t2.connect_seq", 12), ("t2.reason", reason),
])

w = wire.challenge_response(0x330004, 0xDEADBEEF, 0x1234, reserved=True)
handshake("ConnectChallengeResponse", w, [
    ("t2.kind", 30), ("t2.proto_version", 0x330004), ("t2.connect_token", 0xDEADBEEF),
    ("t2.connect_seq", 0x1234), ("t2.reserved", True),
])

args = ["+connect", "name Tuba", "x"]
w = wire.connect_request(0x0BADF00D, 77, 0x330004, args)
handshake("ConnectRequest, three arguments", w, [
    ("t2.kind", 32), ("t2.connect_token", 0x0BADF00D), ("t2.connect_seq", 77),
    ("t2.proto_version", 0x330004), ("t2.reserved", False), ("t2.connect_argc", 3),
] + [("t2.connect_arg", a) for a in args])

w = wire.connect_request(1, 2, 0x330004, [])
handshake("ConnectRequest, no arguments", w, [
    ("t2.kind", 32), ("t2.connect_token", 1), ("t2.connect_seq", 2),
    ("t2.proto_version", 0x330004), ("t2.reserved", False), ("t2.connect_argc", 0),
])

w = wire.connect_reject(77, "CR_INVALID_ARGS")
handshake("ConnectReject", w, [
    ("t2.kind", 34), ("t2.connect_seq", 77), ("t2.reason", "CR_INVALID_ARGS"),
])

w = wire.connect_accept(0x0BADF00D, 77, 0x330004, 3)
handshake("ConnectAccept", w, [
    ("t2.kind", 36), ("t2.connect_token", 0x0BADF00D), ("t2.connect_seq", 77),
    ("t2.proto_version", 0x330004), ("t2.client_id", 3),
])

w = wire.disconnect(0x0BADF00D, 77, "Server quit")
handshake("Disconnect", w, [
    ("t2.kind", 38), ("t2.connect_token", 0x0BADF00D), ("t2.connect_seq", 77),
    ("t2.reason", "Server quit"),
])

# A request with more arguments than the engine reads: it stops at the count.
w = BitWriter()
w.uint(32, 8)
w.uint(5, 32)
w.uint(6, 32)
w.uint(0x330004, 32)
w.flag(False)
w.uint(17, 32)
handshake("ConnectRequest, 17 arguments", w, [
    ("t2.kind", 32), ("t2.connect_token", 5), ("t2.connect_seq", 6),
    ("t2.proto_version", 0x330004), ("t2.reserved", False), ("t2.connect_argc", 17),
    ("t2.stop", "more connect arguments than the engine accepts (17)"),
], status="stopped")

# -- Other packets ------------------------------------------------------------

add("GameHeartbeat (info packet)", bytes([22, 0, 1, 2]), "info", "stopped", [
    ("t2.kind", 22), ("t2.payload_bytes", 3),
])

add("unknown type byte", bytes([40, 0, 0]), "unknown", "malformed", None)

truncated = wire.challenge_request(0x330004, 7, "abc").tobytes()[:5]
add("truncated ConnectChallengeRequest", truncated, "handshake", "malformed", None)

# Connection packets. Header: game flag, connect sequence bit, sequence,
# highest ack, packet type, ack byte count, then the ack mask.
def data_header(seq, high, ptype, ack_bytes, mask=0):
    w = BitWriter()
    w.flag(True)
    w.uint(0, 1)
    w.uint(seq, 9)
    w.uint(high, 9)
    w.uint(ptype, 2)
    w.uint(ack_bytes, 3)
    w.uint(mask, 8 * ack_bytes)
    return w


# A data packet read to its end: a rate update, then the client head with
# nothing present (move ack, then one flag per optional part), no events and no
# ghosts. Only the status is checked; the tree is covered by the retail join.
w = data_header(5, 4, 0, 2, 0x1234)
w.flag(True)
w.uint(100, 10)
w.uint(800, 10)
w.flag(False)
w.uint(7, 32)          # last move acknowledged
for _ in range(5):     # flash, indicators, observer, sensor ping, sensor jammed
    w.flag(False)
w.flag(False)          # control object follows
w.flag(False)          # target word follows
w.flag(False)          # field of view follows
w.flag(False)          # events: no unguaranteed event
w.flag(False)          # events: no guaranteed event
w.flag(False)          # ghosts follow
add("data packet, rate update, head and empty lists", w.tobytes(), "data", "complete", None)

w = data_header(6, 5, 1, 0)
pad = len(w.tobytes()) * 8 - len(w.bits)
add("ping packet, header only", w.tobytes(), "data", "complete", [
    ("t2.game_flag", True), ("t2.connect_seq_bit", 0), ("t2.seq", 6),
    ("t2.highest_ack", 5), ("t2.packet_type", 1), ("t2.ack_bytes", 0),
    ("t2.trailing_bits", pad),
])

add("data packet with packet type 3", data_header(1, 0, 3, 0).tobytes(), "data", "malformed", None)
add("data packet with 5 ack bytes", data_header(1, 0, 0, 5).tobytes(), "data", "malformed", None)

# -- Differential Huffman: random strings inside ConnectReject, decoded by the
# reference here and by the dissector. Covers both the coded and the plain
# branch, and text that runs past the packet.

def pack(bits):
    padded = bits + [0] * (-len(bits) % 8)
    out = bytearray()
    for i in range(0, len(padded), 8):
        out.append(sum(b << j for j, b in enumerate(padded[i:i + 8])))
    return bytes(out)


def reference_reject(bits):
    """Decode a ConnectReject's reason from its bits, as the engine does.

    Returns (status, reason bytes, bits used, bits in the packet). The packet is
    whole bytes, so the bits are padded out before reading.
    """
    bits = bits + [0] * (-len(bits) % 8)
    start = 40  # the type byte and the sequence
    try:
        text, pos = huffman().read(bits, start)
    except IndexError:
        return "malformed", None, None, len(bits)
    if len(bits) - pos >= 8:
        return "malformed", None, pos, len(bits)
    return "complete", text, pos, len(bits)


rng = random.Random(20260726)
for i in range(300):
    seq = rng.getrandbits(32)
    # Most cases start with a coded string of a plausible length, so they decode.
    body = [rng.randint(0, 1) for _ in range(rng.choice([24, 80, 200, 600]))]
    if rng.random() < 0.7:
        length = rng.randint(0, 24)
        body = [1] + [(length >> j) & 1 for j in range(8)] + [
            rng.randint(0, 1) for _ in range(40 + rng.randint(0, 200))]
    head = [(34 >> j) & 1 for j in range(8)] + [(seq >> j) & 1 for j in range(32)]
    full = head + body

    status, text, used, _ = reference_reject(full)
    if status == "malformed" and used is not None and rng.random() < 0.5:
        # Cut the packet to the bits the reason used, so this case decodes.
        full = full[:used]
        status, text, used, _ = reference_reject(full)
    if status == "complete":
        # The packet is the bits the reason used, padded to a whole byte.
        data = pack(full[:used])
        leaves = [
            ("t2.kind", 34),
            ("t2.connect_seq", seq),
            ("t2.reason", text.decode("latin-1")),
            ("t2.trailing_bits", len(data) * 8 - used),
        ]
    else:
        data, leaves = pack(full), None
    add(f"random reject {i}", data, "handshake", status, leaves)


def write_expected(path):
    lines = ["-- Written by tools/wireshark/tests/make_fixtures.py. Do not edit.", "return {"]
    for case in cases:
        leaves = case["leaves"]
        if leaves is None:
            leaf_text = "nil"
        else:
            leaf_text = "{" + ", ".join(
                "{" + lua(name) + ", " + lua(value) + "}" for name, value in leaves) + "}"
        lines.append(
            f"  {{ label = {lua(case['label'])}, kind = {lua(case['kind'])}, "
            f"status = {lua(case['status'])}, leaves = {leaf_text} }},")
    lines.append("}")
    path.write_text("\n".join(lines) + "\n")


# Retail's own Huffman strings. The initial block of a recording is bit-packed,
# and its strings were coded by retail's HuffmanProcessor, at any bit offset.
# Decoding there with our tree gives game vocabulary; the stock tree gives none,
# which is how the letter-and-digit weighting was confirmed against retail.
VOCAB = [b".dsq", b"Hud", b"_male", b"Turret", b"Vehicle", b"Generator", b"com_icon"]


def retail_string_cases(block):
    bits = [(b >> j) & 1 for b in block for j in range(8)]
    tree = huffman()
    vocab, others = [], []
    for start in range(len(bits) - 16):
        if bits[start] != 1:
            continue  # game vocabulary sits in coded strings
        try:
            text, end = tree.read(bits, start)
        except IndexError:
            continue
        if any(word in text for word in VOCAB):
            vocab.append((start, text, end))
    rng = random.Random(7)
    for start in rng.sample(range(len(bits) - 16), 400):
        try:
            text, end = tree.read(bits, start)
        except IndexError:
            continue
        others.append((start, text, end))
    return vocab[:400] + others[:200]


def write_retail_strings(demo):
    block = rec_packets.read_initial_block(demo)
    (OUT / "retail_initial_block.bin").write_bytes(block)
    entries = retail_string_cases(block)
    lines = ["-- Written by tools/wireshark/tests/make_fixtures.py. Do not edit.", "return {"]
    for start, text, end in entries:
        lines.append(f"  {{ offset = {start}, text = {lua(text.decode('latin-1'))}, endpos = {end} }},")
    lines.append("}")
    (OUT / "retail_strings.lua").write_text("\n".join(lines) + "\n")
    return len(entries)


def main():
    OUT.mkdir(exist_ok=True)
    wire.write_pcap(OUT / "synthetic.pcap", [c["data"] for c in cases])
    write_expected(OUT / "expected.lua")
    print(f"wrote {len(cases)} synthetic packets to {OUT / 'synthetic.pcap'}")

    recordings = pathlib.Path(os.environ.get("TRIBES2_DIR", DEFAULT_TRIBES2)) / "Classic" / "recordings"
    retail = OUT / "retail"
    retail.mkdir(exist_ok=True)
    demos = sorted(recordings.glob("*.rec")) if recordings.is_dir() else []
    if not demos:
        print(f"no recordings in {recordings}; skipping retail fixtures", file=sys.stderr)
        return 0
    for demo in demos:
        datagrams = list(rec_packets.read_datagrams(demo))
        wire.write_pcap(retail / (demo.stem + ".pcap"), datagrams, src_port=28000, dst_port=28001)
        # The start block is the state the recording's packets are read against.
        (retail / (demo.stem + ".start.bin")).write_bytes(rec_packets.read_initial_block(demo))
    count = write_retail_strings(demos[0])
    print(f"wrote {len(demos)} retail pcaps and {count} retail strings to {retail}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
