#!/usr/bin/env python3
"""Read the datagrams a Tribes 2 client received, out of a demo recording.

A .rec file keeps the packets its client was sent, byte for byte, so retail
traffic can be replayed through the dissector without a capture. Layout, from
GameConnection's demo writer (netConnection.cpp recordBlock) and t2-demo-parser
(MIT, github.com/exogen/t2-demo-parser):

    u8 length, ident string, u32 protocol version, u32 length in ms,
    u32 initial block size, initial block (raw bits, not compressed),
    then a raw deflate stream of blocks, each a u16 (type << 12 | size)
    followed by `size` bytes. Type 0 blocks hold one received datagram.
"""

import pathlib
import struct
import sys
import zlib

BLOCK_PACKET = 0


def _split(data):
    """Return (initial block, deflated block stream) of a recording's bytes."""
    strlen = data[0]
    header_len = 1 + strlen + 12
    _version, _length_ms, initial_size = struct.unpack_from("<III", data, 1 + strlen)
    initial = data[header_len:header_len + initial_size]
    return initial, data[header_len + initial_size:]


def read_initial_block(path):
    """The recording's initial block: the state the stream starts from, bit-packed."""
    return _split(pathlib.Path(path).read_bytes())[0]


def read_datagrams(path):
    """Yield the datagrams of a demo's packet blocks, in order."""
    stream = _split(pathlib.Path(path).read_bytes())[1]

    # Raw deflate (no zlib header). A truncated final block is fine: the blocks
    # before it are complete.
    inflated = zlib.decompressobj(-15).decompress(stream)

    off = 0
    while off + 2 <= len(inflated):
        (type_size,) = struct.unpack_from("<H", inflated, off)
        size = type_size & 0xFFF
        block_type = type_size >> 12
        off += 2
        if off + size > len(inflated):
            break
        if block_type == BLOCK_PACKET:
            yield inflated[off:off + size]
        off += size


def main(argv):
    if len(argv) != 2:
        print("usage: rec_packets.py DEMO.rec", file=sys.stderr)
        return 2
    count = 0
    for datagram in read_datagrams(argv[1]):
        count += 1
        print(f"{count:5d} {len(datagram):5d} {datagram[:4].hex()}")
    print(f"{count} packet blocks", file=sys.stderr)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
