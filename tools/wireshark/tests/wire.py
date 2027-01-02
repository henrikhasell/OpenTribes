#!/usr/bin/env python3
"""Reference writer for the Tribes 2 handshake, and a pcap writer.

Everything here is written from the engine source, not from t2.lua, so the
dissector is tested against a second reading of the same code:

  * BitWriter     -- Torque's BitStream write side, least-significant bit first.
  * Huffman       -- HuffmanProcessor (bitStream.cpp): buildTables, generateCodes,
                     writeHuffBuffer and readHuffBuffer.
  * handshake_*   -- the writes in netInterface.cpp and gameConnection.cpp.
  * write_pcap    -- Ethernet, IPv4 and UDP around each datagram.
"""

import pathlib
import struct
import sys

HERE = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
from gen_tables import huffman_frequencies, BITSTREAM  # noqa: E402


class BitWriter:
    def __init__(self):
        self.bits = []

    def flag(self, value):
        self.bits.append(1 if value else 0)
        return value

    def uint(self, value, width):
        if value < 0 or value >= 1 << width:
            raise ValueError(f"{value} does not fit in {width} bits")
        for i in range(width):
            self.bits.append((value >> i) & 1)

    def tobytes(self):
        out = bytearray()
        for i in range(0, len(self.bits), 8):
            chunk = self.bits[i:i + 8]
            byte = 0
            for j, b in enumerate(chunk):
                byte |= b << j
            out.append(byte)
        return bytes(out)


class Huffman:
    """The engine's string code, built the way HuffmanProcessor::buildTables does."""

    def __init__(self, freqs):
        leaves = []
        for i in range(256):
            alnum = (48 <= i <= 57) or (65 <= i <= 90) or (97 <= i <= 122)
            leaves.append({"pop": freqs[i] + (1 if alnum else 0) + 1, "symbol": i})

        nodes = [None]  # slot 0 becomes the root at the end
        wraps = [("leaf", i) for i in range(256)]

        def pop(w):
            return nodes[w[1]]["pop"] if w[0] == "node" else leaves[w[1]]["pop"]

        def index(w):
            return w[1] if w[0] == "node" else -(w[1] + 1)

        count = 256
        while count != 1:
            min1, min2 = 0xFFFFFFFE, 0xFFFFFFFF
            i1 = i2 = -1
            for i in range(count):
                p = pop(wraps[i])
                if p < min1:
                    min2, i2 = min1, i1
                    min1, i1 = p, i
                elif p < min2:
                    min2, i2 = p, i
            nodes.append({
                "pop": pop(wraps[i1]) + pop(wraps[i2]),
                "index0": index(wraps[i1]),
                "index1": index(wraps[i2]),
            })
            merge, nuke = min(i1, i2), max(i1, i2)
            wraps[merge] = ("node", len(nodes) - 1)
            if nuke != count - 1:
                wraps[nuke] = wraps[count - 1]
            count -= 1

        nodes[0] = nodes[wraps[0][1]]
        self.nodes = nodes
        self.leaves = leaves
        self.codes = {}
        self._generate(0, [])

    def _generate(self, index, bits):
        if index < 0:
            self.codes[self.leaves[-(index + 1)]["symbol"]] = bits
            return
        node = self.nodes[index]
        self._generate(node["index0"], bits + [0])
        self._generate(node["index1"], bits + [1])

    def write(self, w, text):
        """writeHuffBuffer: a flag for coded text, a byte count, then the bytes or codes."""
        numbits = sum(len(self.codes[c]) for c in text)
        if numbits >= len(text) * 8:
            w.flag(False)
            w.uint(len(text), 8)
            for c in text:
                w.uint(c, 8)
        else:
            w.flag(True)
            w.uint(len(text), 8)
            for c in text:
                w.bits.extend(self.codes[c])

    def read(self, bits, pos):
        """readHuffBuffer on a list of bits. Returns (text, next position)."""
        coded = bits[pos]
        pos += 1
        length = sum(bits[pos + i] << i for i in range(8))
        pos += 8
        out = bytearray()
        if coded:
            for _ in range(length):
                index = 0
                while index >= 0:
                    bit = bits[pos]
                    pos += 1
                    node = self.nodes[index]
                    index = node["index1"] if bit else node["index0"]
                out.append(self.leaves[-index - 1]["symbol"])
        else:
            for _ in range(length):
                out.append(sum(bits[pos + i] << i for i in range(8)))
                pos += 8
        return bytes(out), pos


_HUFFMAN = None


def huffman():
    global _HUFFMAN
    if _HUFFMAN is None:
        _HUFFMAN = Huffman(huffman_frequencies(BITSTREAM.read_text()))
    return _HUFFMAN


def write_string(w, text):
    """BitStream::writeString on a packet stream with no string buffer."""
    if isinstance(text, str):
        text = text.encode("ascii")
    huffman().write(w, text)


# The handshake packets. Each mirrors the writes in netInterface.cpp (type byte,
# then the fields in order); GameConnection's payloads are the last two shapes.
# Each returns its BitWriter, so a caller has both the bytes and the bit count.

def challenge_request(version, seq, password, reserved=False):
    w = BitWriter()
    w.uint(26, 8)
    w.uint(version, 32)
    w.uint(seq, 32)
    write_string(w, password)
    w.flag(reserved)
    return w


def challenge_reject(seq, reason):
    w = BitWriter()
    w.uint(28, 8)
    w.uint(seq, 32)
    write_string(w, reason)
    return w


def challenge_response(version, token, seq, reserved=False):
    w = BitWriter()
    w.uint(30, 8)
    w.uint(version, 32)
    w.uint(token, 32)
    w.uint(seq, 32)
    w.flag(reserved)
    return w


def connect_request(token, seq, version, args):
    w = BitWriter()
    w.uint(32, 8)
    w.uint(token, 32)
    w.uint(seq, 32)
    w.uint(version, 32)
    w.flag(False)
    w.uint(len(args), 32)
    for arg in args:
        write_string(w, arg)
    return w


def connect_reject(seq, reason):
    w = BitWriter()
    w.uint(34, 8)
    w.uint(seq, 32)
    write_string(w, reason)
    return w


def connect_accept(token, seq, version, client_id):
    w = BitWriter()
    w.uint(36, 8)
    w.uint(token, 32)
    w.uint(seq, 32)
    w.uint(version, 32)
    w.uint(client_id, 32)
    return w


def disconnect(token, seq, reason):
    w = BitWriter()
    w.uint(38, 8)
    w.uint(token, 32)
    w.uint(seq, 32)
    write_string(w, reason)
    return w


# pcap, with Ethernet, IPv4 and UDP around each datagram.

def _ipv4_checksum(header):
    total = 0
    for i in range(0, len(header), 2):
        total += (header[i] << 8) | header[i + 1]
    while total >> 16:
        total = (total & 0xFFFF) + (total >> 16)
    return (~total) & 0xFFFF


def udp_frame(payload, src_port, dst_port):
    udp = struct.pack(">HHHH", src_port, dst_port, 8 + len(payload), 0) + payload
    ip = bytearray(struct.pack(">BBHHHBBH4s4s", 0x45, 0, 20 + len(udp), 0, 0x4000,
                               64, 17, 0, bytes([127, 0, 0, 1]), bytes([127, 0, 0, 1])))
    ip[10:12] = struct.pack(">H", _ipv4_checksum(bytes(ip)))
    eth = bytes(12) + struct.pack(">H", 0x0800)
    return eth + bytes(ip) + udp


def write_pcap(path, datagrams, src_port=28001, dst_port=28000):
    """datagrams: a list of bytes, or of (bytes, src_port, dst_port)."""
    out = bytearray(struct.pack("<IHHiIII", 0xA1B2C3D4, 2, 4, 0, 0, 65535, 1))
    for i, item in enumerate(datagrams):
        if isinstance(item, tuple):
            payload, sp, dp = item
        else:
            payload, sp, dp = item, src_port, dst_port
        frame = udp_frame(payload, sp, dp)
        out += struct.pack("<IIII", i, 0, len(frame), len(frame))
        out += frame
    pathlib.Path(path).write_bytes(bytes(out))
