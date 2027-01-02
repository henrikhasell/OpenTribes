# Tribes 2 Wireshark dissector

A Wireshark dissector for the Tribes 2 network protocol, as retail speaks it.
It is one Lua file, `t2.lua`, so there is no build.

It decodes a connection from its handshake, keeps the connection's ghost state
(which ghost index holds which class, which one is the control object, which
datablock each ghost uses) in capture order, and reads every server packet
against that state. A server packet is shown `complete` only when its bits run
to the end of the datagram; anything it cannot read is shown as `stopped` with
the reason, and a misread is shown as `malformed`.

## Oracle

The retail server is the oracle. What retail sends is evidence; what the
OpenTribes server sends is not, and the OpenTribes engine's writers are not
used to decide what the protocol is.

Evidence in the test suite, from strongest to weakest:

- **A retail join.** `tests/out/retail_join.pcap` is a capture of the retail
  dedicated server and the retail client joining it, from the handshake on. The
  four handshake packets read to their end with the values retail sent, and all
  1,599 server datagrams read to their end from an empty connection state.
- **Recordings.** The 33 demos in `Classic/recordings` are the client's view of
  packets from a server that is not established here: their start blocks read
  exactly, and their 4,914 packets read to their end from the start block's
  state. Their server is not known to be retail, so these checks say the decoder
  is consistent with those bytes, not that they are retail's.
- **Our own writer.** `synthetic.pcap` is built by `tests/wire.py`, which writes
  handshake and data packets from the OpenTribes engine's source. These are unit
  tests of the decoder. They say nothing about what retail sends.

### Making the retail join capture

The capture is local game traffic, so it is git-ignored under `tests/out/`.
Make it by hand, from the repository root:

```sh
sudo tcpdump -i any -s 0 -U -w tools/wireshark/tests/out/retail_join.pcap 'udp portrange 28000-28001'
PYTHONPATH=scripts python3 -m launch retail --dedicated --telnet-port 2325
PYTHONPATH=scripts python3 -m launch retail --connect local --telnet-port 2324
```

Let the client join and sit in the mission for a minute or two, then stop the
capture and both games. Use the `retail` launch mode for the server. `just
dedicated` runs the `opentribes` binary, not retail, so it is not an oracle.
`launch` removes compiled `.dso` scripts from `GameData` each time it starts.

## Install

1. Install Wireshark. `wireshark-cli` provides `tshark`; `wireshark-qt` is the
   GUI.
2. Put the plugin where Wireshark loads personal Lua plugins. On Linux that is
   usually `~/.local/lib/wireshark/plugins/`, and Wireshark's *About → Folders*
   shows the exact path. A symlink keeps it current:

   ```sh
   ln -s "$PWD/tools/wireshark/t2.lua" ~/.local/lib/wireshark/plugins/t2.lua
   ```

3. Open a capture and filter on `t2`. The dissector claims UDP ports 28000 and
   28001. For another port, use *Decode As* → UDP port → Tribes 2.

To capture a join for analysis, use the commands above; any capture of the
retail server on those ports works.

## Connections

The state is built in capture order and kept per connection (the two endpoints).

- The server is the end that sends the handshake's replies (ConnectChallengeReject,
  ConnectChallengeResponse, ConnectReject, ConnectAccept). A request from one end
  (ConnectChallengeRequest, ConnectRequest) names the other end as the server.
- A `ConnectAccept` starts the state. A `ConnectRequest` ends any earlier one.
- A capture that starts mid-connection has no handshake. Its server is taken from
  the ports (28000 or 28001), and its data packets show their header and say that
  the ghost state is not known. A capture with neither port, or both, says the
  direction is not known.
- Packets the client sends are decoded in the same way. The server's last move
  acknowledgement, from its packets, says which of the client's moves it has
  already acknowledged; until a server packet has been seen, those moves are not
  labelled.
- A frame Wireshark decodes again keeps its first result, so a filter does not
  change what the state means.

## What is decoded

| Traffic | Decoded |
| --- | --- |
| Handshake: ConnectChallengeRequest, ConnectChallengeReject, ConnectChallengeResponse, ConnectRequest (with its connect arguments), ConnectReject, ConnectAccept, Disconnect | Every field, including the Huffman-coded strings. The retail join reads exactly. |
| Server data packets, with the connection's state | The header and ack mask; the rate fields; the client head (move acknowledgement, flash, indicators, observer, sensors, the control object and its class's packet data, targets, field of view); the event list (all 26 classes have readers, see below); the ghost list (new, update, deleted), each ghost's body read from its class's layout, with the state choosing new or update and the body's subject |
| Client data packets, with the server's last move acknowledgement | The header, the rate fields and the camera flag; the control object checksum (shown as a value: 0 means none held, or a request for the state); the moves, each read as `Move::unpack` reads it (yaw, pitch and roll when sent, x, y and z, freelook, and six triggers), with the moves the server has acknowledged labelled; the field of view; and the events the client sends, checked against the direction each event's declaring macro gives (`T2.EVENT_DIRECTIONS`, generated). Nothing follows the events: the client ghosts nothing to the server. All 1,502 client data packets of the retail join read to their end. |
| Demo start blocks (for the recordings) | The string table, datablocks, the connection's state, ghosts, the control object and the mission |

Each event class's reader follows the engine's unpack order. The captures
exercise most of them; events not seen in any capture are unverified.

Ghost bodies are walked node by node, and every value is shown. The Player
body's nodes are named, from exogen's TypeScript decoder (`GHOST_NAMES` in
`t2.lua`, with the decoder's functions cited there); the captures reach most of
them, and the thread and cloak paths are named from the layout's structure. The
other ghost classes and the datablock bodies still show their values as
`Node N` or `Datablock`, so their fields are not named yet.

## What is not decoded

- The meaning of the control checksum. A client packet's checksum is shown as a
  value. Checking it against the control object's state needs the CRC that
  `GameBase::getPacketDataChecksum` takes over the packet data as the server last
  sent it, which the dissector does not compute yet.
- Info packet payloads (GameInfo, GameHeartbeat and the master-server packets):
  the type is shown, the payload is a byte count.
- Ghost bodies of `MissionArea`, `Trigger`, `Sky` and `WaterBlock`, which the
  engine reads by hand rather than from a layout, and `TerrainBlock`'s tail. None
  of them is in the recordings or the retail join.
- Wheel counts for vehicle shapes other than `vehicle_land_mpbase.dts`. A wheel
  count comes from the shape file's wheel nodes (WheeledVehicleData::preload), so
  the stream does not carry it. The one value here, 6, is calibrated against the
  recordings: it is the one at which every start block and packet reads to its
  end (1 to 8 were tried). A retail capture with a Mobile Base Vehicle in view
  should confirm it. Packets that need another shape's count stop.

## Checks

`just wireshark-test` runs these.

- **Retail join** (when the capture is present). Four handshake packets read to
  their end; every server datagram reads to its end from an empty state; every
  client data packet reads to its end, and those packets carry moves and the
  datablock challenge answer. The client's moves in this capture are idle (no
  movement, yaw, freelook or trigger), so those fields are checked by the next
  item instead.
- **Hand-built client packets** (`tests/run.lua`, section 3d). A client packet with
  a raw yaw, a position, a trigger and the server's acknowledgement reads to its
  end with those values, and a server-to-client event sent by the client is
  refused. The packets follow the engine's layout (gameConnection.cpp:1496,
  netEvent.cpp:175), so they test the reader against that layout, not against
  retail.
- **Recordings** (when the recordings are present). Each start block reads to its
  exact size, by the engine's own test (`replayDemoRecord`, `netConnection.cpp`); every packet
  reads to its end.
- **Retail strings.** Huffman strings in a recording's initial block, coded by
  retail's own writer, decode to the same text in this decoder and in the Python
  reference. Their vocabulary (`.dsq`, `Hud`, `Turret`) is what shows the tree is
  the retail one: in a one-off comparison, the stock tree without the
  letter-and-digit weighting produced no `.dsq` or `Hud` at all.
- **Synthetic packets** (unit tests, our writer). Each handshake and data packet
  built by `tests/wire.py` reads back the fields the writer put in.
- **Robustness.** 5,000 random datagrams: none leaks a Lua error.
- **Real Wireshark.** `tests/smoke_tshark.sh` loads the plugin into `tshark` and
  decodes the fixtures, and the retail join when it is present, counting the
  client's packets among them. It runs `tshark` with a home directory of its own,
  so a copy installed in the personal plugin folder does not register the protocol
  twice. It is skipped when `tshark` is not installed.

## Layout

- `t2.lua` — the dissector. The engine-derived tables near the top are generated.
- `gen_tables.py` — regenerates those tables from the engine's sources
  (`bitStream.cpp`, `netClassTableTribes2.h`, the macros that declare each event,
  and the T2 layout headers). It checks
  the bounds the engine asserts, and `--check` fails when the tables are stale.
- `tests/rec_packets.py` — reads datagrams and start blocks out of `.rec` files.
- `tests/wire.py` — the Python writer for synthetic packets (our writer, see above).
- `tests/make_fixtures.py` — builds `tests/out/`, which is git-ignored.
- `tests/run.lua` — the Lua tests (plain Lua; runs under Lua 5.1, LuaJIT and later).
- `tests/smoke_tshark.sh` — loads the plugin into `tshark`.

## Regenerating the tables

Run `python3 tools/wireshark/gen_tables.py` after an engine change to the
Huffman frequencies, the class lists, an event's direction, or a layout. `run.lua` fails until the
generated blocks are current.
