-- Tests for t2.lua. Run from anywhere, after make_fixtures.py:
--
--     lua tools/wireshark/tests/run.lua
--
-- Plain Lua 5.1 and later. The dissector is loaded without Wireshark, so the
-- decoder is tested directly; the glue is then loaded against a mock of the
-- Wireshark API. Expected results come from make_fixtures.py, which reads the
-- engine sources a second time rather than this file.

local here = (arg and arg[0] or ""):match("^(.*)/[^/]*$") or "."
local dissector_path = here .. "/../t2.lua"
local out = here .. "/out"

local failures = 0
local function check(cond, message)
   if not cond then
      failures = failures + 1
      print("FAIL " .. message)
   end
   return cond
end

-- pcap, as make_fixtures.py writes it: little-endian, Ethernet, IPv4, UDP.

local function u16le(s, i) return s:byte(i) + s:byte(i + 1) * 256 end
local function u32le(s, i) return u16le(s, i) + u16le(s, i + 2) * 65536 end
local function u16be(s, i) return s:byte(i) * 256 + s:byte(i + 1) end

-- Each record is { payload, sport, dport }. Frames may be Ethernet (1) or Linux
-- cooked, as tcpdump -i any writes them (276); IPv4 and UDP only.
local function read_udp(path)
   local f = assert(io.open(path, "rb"), "cannot open " .. path)
   local data = f:read("*a")
   f:close()
   assert(u32le(data, 1) == 0xA1B2C3D4, "not a little-endian pcap: " .. path)
   local linktype = u32le(data, 21)
   local skip = linktype == 276 and 20 or 14
   local records, pos = {}, 25
   while pos + 15 <= #data do
      local incl = u32le(data, pos + 8)
      local frame = data:sub(pos + 16, pos + 15 + incl)
      pos = pos + 16 + incl
      local ip = frame:sub(skip + 1)
      if ip:byte(10) == 17 then
         local ihl = (ip:byte(1) % 16) * 4
         local udp_len = u16be(ip, ihl + 5)
         records[#records + 1] = {
            payload = ip:sub(ihl + 9, ihl + udp_len),
            sport = u16be(ip, ihl + 1),
            dport = u16be(ip, ihl + 3),
         }
      end
   end
   return records
end

local function read_pcap(path)
   local payloads = {}
   for i, rec in ipairs(read_udp(path)) do
      payloads[i] = rec.payload
   end
   return payloads
end

-- The leaves of a result's tree, in order, as {name, value} pairs.
local function leaves_of(nodes, out)
   out = out or {}
   for _, n in ipairs(nodes) do
      if n.children then
         leaves_of(n.children, out)
      elseif n.name then
         out[#out + 1] = { n.name, n.value }
      end
   end
   return out
end

local function declared_names()
   local names = {}
   for _, f in ipairs(T2.FIELDS) do names[f[1]] = true end
   return names
end

local function check_names(result, label)
   local names = declared_names()
   for _, leaf in ipairs(leaves_of(result.nodes)) do
      check(names[leaf[1]], label .. ": undeclared field " .. leaf[1])
   end
end

-------------------------------------------------------------------------------
-- 1. The generated tables are current with the engine.

do
   local cmd = "python3 " .. here .. "/../gen_tables.py --check >/dev/null 2>&1"
   local ok, _, code = os.execute(cmd)
   local passed
   if type(ok) == "number" then passed = ok == 0 else passed = ok == true and (code or 0) == 0 end
   check(passed, "t2.lua generated tables are stale; run tools/wireshark/gen_tables.py")
end

dofile(dissector_path)

-- Sanity: the tables the decoder reads have the sizes the engine implies.
check(#T2.HUFF_FREQS == 256, "Huffman table has 256 entries")
check(#T2.EVENT_NAMES == 26, "26 event classes")
check(#T2.OBJECT_NAMES == 53, "53 object classes")

-------------------------------------------------------------------------------
-- 2. Synthetic packets, against the expectations written from the engine.

do
   local payloads = read_pcap(out .. "/synthetic.pcap")
   local expected = dofile(out .. "/expected.lua")
   check(#payloads == #expected, string.format("synthetic.pcap has %d packets, expected has %d",
      #payloads, #expected))

   local mismatches = 0
   for i, exp in ipairs(expected) do
      local result = T2.describe(payloads[i])
      local label = exp.label
      local ok = check(result.kind == exp.kind, string.format("%s: kind %s, want %s",
         label, tostring(result.kind), exp.kind))
      ok = check(result.status == exp.status, string.format("%s: status %s, want %s (%s)",
         label, tostring(result.status), exp.status, result.summary)) and ok
      if exp.leaves then
         local got = leaves_of(result.nodes)
         local same = #got == #exp.leaves
         for j = 1, math.min(#got, #exp.leaves) do
            if not (got[j][1] == exp.leaves[j][1] and got[j][2] == exp.leaves[j][2]) then
               same = false
               check(false, string.format("%s: leaf %d is %s=%s, want %s=%s", label, j,
                  got[j][1], tostring(got[j][2]), exp.leaves[j][1], tostring(exp.leaves[j][2])))
               break
            end
         end
         check(same, label .. ": leaves differ from the reference")
         ok = same and ok
      end
      check(not result.summary:find("attempt to") and not result.summary:find("bad argument"),
         label .. ": internal error: " .. result.summary)
      check_names(result, label)
      if not ok then mismatches = mismatches + 1 end
   end
   print(string.format("synthetic: %d packets, %d with mismatches", #payloads, mismatches))
end

-------------------------------------------------------------------------------
-- 3. Recordings. Each recording's start block is read first, which gives the
-- connection state its packets are read against; then every packet the recording
-- holds must read to its end. A recording is the client's view of retail's
-- packets, so these are checks against retail's own bytes.

do
   local files, total, complete, starts_bad = 0, 0, 0, 0
   local retail = out .. "/retail"
   local listing = io.popen('ls "' .. retail .. '" 2>/dev/null')
   local names = {}
   if listing then
      for name in listing:lines() do
         if name:match("%.pcap$") then names[#names + 1] = name end
      end
      listing:close()
   end
   table.sort(names)

   for _, name in ipairs(names) do
      local stem = name:gsub("%.pcap$", "")
      local start_file = io.open(retail .. "/" .. stem .. ".start.bin", "rb")
      if not start_file then
         print(string.format("%s: no start block fixture", stem))
      else
         local bytes = start_file:read("*a")
         start_file:close()
         files = files + 1
         local start = T2.describe_start_block(bytes)
         if not check(start.status == "complete",
               string.format("%s: start block %s (%s)", stem, start.status, start.summary)) then
            starts_bad = starts_bad + 1
         else
            local payloads = read_pcap(retail .. "/" .. name)
            local conn = start.conn
            local last_seq
            local gaps = 0
            for _, payload in ipairs(payloads) do
               total = total + 1
               local result = T2.describe(payload, conn)
               check(result.kind == "data", stem .. ": not a data packet")
               if result.status == "complete" then
                  complete = complete + 1
               else
                  check(false, string.format("%s: seq %s %s (%s)", stem, tostring(result.seq),
                     result.status, result.stop or result.summary))
               end
               if last_seq and result.seq then
                  if (result.seq - last_seq) % 512 ~= 1 then gaps = gaps + 1 end
               end
               last_seq = result.seq or last_seq
               check_names(result, stem)
            end
            check(gaps == 0, string.format("%s: %d sequence gaps", stem, gaps))
         end
      end
   end

   if files == 0 then
      print("recordings: no start blocks in " .. retail .. " (run make_fixtures.py with TRIBES2_DIR set)")
   else
      print(string.format("recordings: %d start blocks read, %d not exact; %d of %d data packets read to the end",
         files, starts_bad, complete, total))
   end
end

-------------------------------------------------------------------------------
-- 3b. Retail's own strings. The initial block of a recording holds Huffman
-- strings coded by retail, at any bit offset. Each entry was decoded by the
-- Python reference from the engine source; the dissector must agree exactly.

do
   local f = io.open(out .. "/retail_initial_block.bin", "rb")
   if not f then
      print("retail strings: no fixture (run make_fixtures.py with TRIBES2_DIR set)")
   else
      local block = f:read("*a")
      f:close()
      local cases = dofile(out .. "/retail_strings.lua")
      local bad, vocab = 0, 0
      for _, c in ipairs(cases) do
         local r = T2.reader(block)
         r.pos = c.offset
         local ok, text = pcall(function() return r:string() end)
         if not ok or text ~= c.text or r.pos ~= c.endpos then
            bad = bad + 1
            if bad <= 3 then
               print(string.format("  retail string at bit %d: got %s, want %q",
                  c.offset, ok and string.format("%q", text) or "error", c.text))
            end
         end
         if c.text:find(".dsq", 1, true) or c.text:find("Hud", 1, true) then vocab = vocab + 1 end
      end
      check(bad == 0, string.format("retail strings: %d of %d decode differently", bad, #cases))
      check(vocab >= 50, "retail strings include game vocabulary (the tree is the retail one)")
      print(string.format("retail strings: %d offsets, %d with game vocabulary", #cases, vocab))
   end
end

-------------------------------------------------------------------------------
-- 3c. A retail join, captured between the retail server (UDP 28000) and the retail
-- client. This is the oracle: the handshake must read to its end with the values
-- the server sent, and every datagram the server sends from its ConnectAccept on
-- must read to its end from an empty connection state. (The capture is made by
-- hand, see README.md; without it this section is skipped.)

do
   local path = out .. "/retail_join.pcap"
   local f = io.open(path, "rb")
   if not f then
      print("retail join: no capture (see README.md to make tests/out/retail_join.pcap)")
   else
      f:close()
      local server_port = 28000
      local conn, handshake, datagrams = nil, {}, 0
      local states, reasons = {}, {}
      local function tally(k) states[k] = (states[k] or 0) + 1 end
      -- The client's side of the same capture.
      local client_datagrams, client_tally, client_reasons = 0, {}, {}
      local moves, answers = 0, 0
      -- The number of nodes in a result's tree that match.
      local function count_nodes(nodes, match)
         local n = 0
         for _, node in ipairs(nodes) do
            if match(node) then n = n + 1 end
            if node.children then n = n + count_nodes(node.children, match) end
         end
         return n
      end
      for _, rec in ipairs(read_udp(path)) do
         local first = rec.payload:byte(1)
         if first and first % 2 == 0 then
            local result = T2.describe(rec.payload)
            handshake[#handshake + 1] = result
            check(result.status == "complete", "retail handshake " .. result.summary .. " is " .. result.status)
            if first == 36 and rec.sport == server_port then
               conn = T2.new_connection()
            end
         elseif rec.sport == server_port and first and first % 2 == 1 and conn then
            datagrams = datagrams + 1
            local result = T2.describe(rec.payload, conn)
            tally(result.status)
            check_names(result, "retail join")
            if result.status ~= "complete" then
               local r = (result.stop or result.summary or ""):gsub("%d+", "N")
               reasons[r] = (reasons[r] or 0) + 1
            end
         elseif rec.dport == server_port and first and first % 2 == 1 then
            -- The client's data packets: its moves, and the events it sends. The
            -- server's last acknowledgement, when it has sent one, is what the
            -- moves are read against.
            client_datagrams = client_datagrams + 1
            local result = T2.describe(rec.payload, { from_client = true, server = conn })
            client_tally[result.status] = (client_tally[result.status] or 0) + 1
            check_names(result, "retail join client")
            if result.status ~= "complete" then
               local r = (result.stop or result.summary or ""):gsub("%d+", "N")
               client_reasons[r] = (client_reasons[r] or 0) + 1
            end
            moves = moves + count_nodes(result.nodes, function(n)
               return n.label ~= nil and n.label:match("^Move %d") ~= nil
            end)
            answers = answers + count_nodes(result.nodes, function(n)
               return n.label ~= nil and n.label:match("^Event CRCChallengeResponseEvent") ~= nil
            end)
         end
      end
      check(#handshake == 4, "retail join has four handshake packets, has " .. #handshake)
      local token = handshake[2] and handshake[2].nodes
      check(datagrams > 0, "retail join has server datagrams after ConnectAccept")
      check((states.complete or 0) == datagrams,
         string.format("retail join: %d of %d server datagrams read to their end",
            states.complete or 0, datagrams))
      for r, n in pairs(reasons) do
         print(string.format("  retail join stop (%d): %s", n, r))
      end
      print(string.format("retail join: %d handshake packets, %d server datagrams read to the end",
         #handshake, states.complete or 0))
      check(client_datagrams > 0, "retail join has client data packets")
      check((client_tally.complete or 0) == client_datagrams,
         string.format("retail join: %d of %d client datagrams read to their end",
            client_tally.complete or 0, client_datagrams))
      check(moves > 0, "retail join: the client's packets carry moves")
      check(answers > 0, "retail join: the client answers the datablock challenge")
      for r, n in pairs(client_reasons) do
         print(string.format("  retail join client stop (%d): %s", n, r))
      end
      print(string.format("retail join client: %d data packets read to the end, %d moves, %d challenge answers",
         client_tally.complete or 0, moves, answers))
   end
end

-------------------------------------------------------------------------------
-- 3d. Client packets built bit by bit, to the layout GameConnection::writePacket's
-- client branch (gameConnection.cpp:1496) and NetConnection's event writer
-- (netEvent.cpp:175) give. They check the reader's fields and the direction rule;
-- the retail join above is what says that layout is the engine's.

-- Packs bits least significant first, as BitStream does.
local function bit_writer()
   local bits = {}
   local w = {}
   function w.bits(value, n)
      for i = 0, n - 1 do bits[#bits + 1] = math.floor(value / 2 ^ i) % 2 end
      return w
   end
   function w.bytes()
      local out = {}
      for i = 1, #bits, 8 do
         local byte = 0
         for j = 0, 7 do byte = byte + (bits[i + j] or 0) * 2 ^ j end
         out[#out + 1] = string.char(byte)
      end
      return table.concat(out)
   end
   return w
end

local function event_class(name)
   for i, n in ipairs(T2.EVENT_NAMES) do
      if n == name then return i - 1 end
   end
   error("no event class " .. name)
end

-- A move as Move::pack writes it: yaw (raw 16-bit, when given), no pitch or
-- roll, x, y and z as 6-bit raw values (16 is zero), freelook, and one trigger.
local function write_move(w, m)
   if m.yaw then w.bits(1, 1).bits(m.yaw, 16) else w.bits(0, 1) end
   w.bits(0, 1).bits(0, 1)
   w.bits(m.px or 16, 6).bits(m.py or 16, 6).bits(m.pz or 16, 6)
   w.bits(m.freelook and 1 or 0, 1)
   for i = 0, 5 do w.bits(m.trigger == i and 1 or 0, 1) end
end

-- A client's data packet: the header, the camera flag, no control checksum, the
-- moves from `first`, no field of view, then the events `write_events` writes.
local function client_packet(first, moves, write_events)
   local w = bit_writer()
   w.bits(1, 1).bits(0, 1).bits(7, 9).bits(0, 9).bits(0, 2).bits(0, 3)  -- header, no ack mask
   w.bits(0, 1).bits(0, 1)                                              -- rate fields
   w.bits(0, 1)                                                         -- camera position
   w.bits(0, 32)                                                        -- control checksum: none
   w.bits(first, 32).bits(#moves, 5)
   for _, m in ipairs(moves) do write_move(w, m) end
   w.bits(0, 1)                                                         -- no field of view change
   write_events(w)
   return w.bytes()
end

local function has_label(nodes, label)
   for _, n in ipairs(nodes) do
      if n.label == label then return true end
      if n.children and has_label(n.children, label) then return true end
   end
   return false
end

do
   local crc = event_class("CRCChallengeResponseEvent")
   local function crc_answer(w)
      w.bits(0, 1).bits(1, 1).bits(0, 1).bits(0, 7)   -- guaranteed, sequence 0
      w.bits(crc, T2.EVENT_BITS).bits(1, 32).bits(2, 32).bits(3, 32)
      w.bits(0, 1)                                    -- the guaranteed list ends
   end
   local moves = {
      { yaw = 16384, px = 32, py = 16, pz = 16, freelook = true, trigger = 2 },  -- a quarter turn, full +x
      {},
   }
   -- The server has acknowledged moves below 6, so move 5 is acknowledged and 6 is not.
   local result = T2.describe(client_packet(5, moves, crc_answer),
      { from_client = true, server = { last_move_ack = 6 } })
   check_names(result, "client packet")
   check(result.status == "complete" and result.kind == "client data",
      "a client packet built by hand is " .. result.kind .. " " .. result.status
      .. " (" .. tostring(result.stop or result.summary) .. ")")
   check(has_label(result.nodes, "Move 5, triggers 2 (acknowledged)"), "move 5 is labelled as acknowledged with its trigger")
   check(has_label(result.nodes, "Move 6"), "move 6 is not labelled as acknowledged")
   check(has_label(result.nodes, "Event CRCChallengeResponseEvent seq 0"), "the challenge answer is read as an event")
   local angle, axis
   for _, l in ipairs(leaves_of(result.nodes)) do
      if l[1] == "t2.move_angle" then angle = l[2] end
      if l[1] == "t2.move_axis" and axis == nil then axis = l[2] end
   end
   check(angle and math.abs(angle - math.pi / 2) < 1e-4, "a raw yaw of 16384 is a quarter turn")
   check(axis == 1.0, "a raw x of 32 is +1")

   -- A packet from the client may not carry a server's event.
   local gravity = event_class("GravityEvent")
   local bad = T2.describe(client_packet(0, {}, function(w)
      w.bits(1, 1).bits(gravity, T2.EVENT_BITS).bits(0, 1).bits(0, 1)
   end), { from_client = true })
   check(bad.status == "malformed" and bad.summary == "Invalid Packet. (invalid direction)",
      "a server-to-client event in a client packet is refused, is " .. bad.status .. " " .. tostring(bad.summary))
end

-------------------------------------------------------------------------------
-- 4. Random datagrams. The decoder must never leak a Lua error: every failure is
-- a malformed result with a reason.

do
   math.randomseed(1234)
   local bad = 0
   local statuses = {}
   for _ = 1, 5000 do
      local len = math.random(0, 80)
      local bytes = {}
      for i = 1, len do bytes[i] = string.char(math.random(0, 255)) end
      local data = table.concat(bytes)
      if len > 0 and math.random() < 0.5 then
         -- Make half of them connection packets, so the data path gets exercised.
         data = string.char(math.random(0, 127) * 2 + 1) .. data:sub(2)
      end
      local result = T2.describe(data)
      statuses[result.status] = (statuses[result.status] or 0) + 1
      local valid = result.status == "complete" or result.status == "stopped" or result.status == "malformed"
      if not valid or result.summary:find("attempt to") or result.summary:find("bad argument") then
         bad = bad + 1
         if bad <= 5 then print("  fuzz: " .. tostring(result.status) .. " " .. result.summary) end
      end
   end
   check(bad == 0, string.format("fuzz: %d datagrams leaked an internal error", bad))
   print(string.format("fuzz: 5000 datagrams (complete %d, stopped %d, malformed %d)",
      statuses.complete or 0, statuses.stopped or 0, statuses.malformed or 0))
end

-------------------------------------------------------------------------------
-- 5. The Wireshark glue, against a mock of the API it calls.

do
   local registrations = {}
   local created = {}
   local function field(kind)
      return function(abbr, label)
         local f = { abbr = abbr, label = label, kind = kind }
         created[#created + 1] = f
         return f
      end
   end
   ProtoField = {
      bool = field("bool"), string = field("string"), float = field("float"),
      uint32 = function(abbr, label) local f = field("uint32")(abbr, label); return f end,
   }
   base = { DEC = 10 }
   Proto = setmetatable({}, {
      __call = function(_, abbr, desc) return { is_proto = true, abbr = abbr, desc = desc } end,
   })
   DissectorTable = {
      get = function(name)
         return { add = function(_, range, proto) registrations[#registrations + 1] = { name, range, proto } end }
      end,
   }

   dofile(dissector_path)
   local proto = registrations[1] and registrations[1][3]
   check(#registrations == 1 and registrations[1][1] == "udp.port" and registrations[1][2] == "28000-28001",
      "registered on udp.port 28000-28001")
   check(proto and proto.fields and #proto.fields == #T2.FIELDS,
      string.format("one ProtoField per declared field (%d)", proto and #proto.fields or -1))

   local function new_tree(log)
      local tree = {}
      function tree:add(item, range, value, text)
         local entry = { range = range, children = new_tree(log) }
         if item.is_proto then
            entry.label = value
         else
            entry.abbr = item.abbr
            entry.value = value
            entry.text = text
         end
         log[#log + 1] = entry
         return entry.children
      end
      return tree
   end

   local function mock_tvb(bytes)
      local tvb = {}
      function tvb:raw() return bytes end
      function tvb:len() return #bytes end
      function tvb:range(off, len)
         off = off or 0
         len = len or (#bytes - off)
         check(off >= 0 and off + len <= #bytes, "range outside the datagram")
         return { offset = off, length = len }
      end
      return tvb
   end

   -- The log is flat: children are recorded alongside their parents.
   local declared = {}
   for _, f in ipairs(created) do declared[f.abbr] = true end

   local payloads = read_pcap(out .. "/synthetic.pcap")
   local seen, bad = 0, 0
   for i = 1, math.min(#payloads, 60) do
      local bytes = payloads[i]
      local pinfo = { cols = {} }
      local log = {}
      proto.dissector(mock_tvb(bytes), pinfo, new_tree(log))
      seen = seen + #log
      check(pinfo.cols.protocol == "T2", "protocol column set")
      check(type(pinfo.cols.info) == "string" and #pinfo.cols.info > 0, "info column set")
      for _, e in ipairs(log) do
         if e.abbr and not declared[e.abbr] then bad = bad + 1 end
         if e.range then
            check(e.range.offset >= 0 and e.range.offset + e.range.length <= #bytes,
               "item range inside the datagram")
         end
      end
   end
   check(bad == 0, "every field item uses a declared ProtoField")
   check(seen > 0, "the glue adds items to the tree")
   print(string.format("glue: %d tree items over %d datagrams", seen, math.min(#payloads, 60)))
end

if failures == 0 then
   print("all tests passed")
   os.exit(0)
else
   print(failures .. " check(s) failed")
   os.exit(1)
end
