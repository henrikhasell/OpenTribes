#!/bin/sh
# Load t2.lua into Wireshark's own Lua engine and decode the fixture captures.
# run.lua tests the decoder as plain Lua; this checks the glue under real
# Wireshark. Skipped when tshark is not installed (TSHARK overrides the name).
set -eu

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
out="$here/out"
tshark=${TSHARK:-tshark}

if ! command -v "$tshark" >/dev/null 2>&1; then
   echo "smoke: $tshark not installed; skipping (sudo pacman -S wireshark-cli)"
   exit 0
fi

errors=$(mktemp)
# Wireshark also loads every plugin in the personal plugin folder, so a checkout
# installed there (as README.md suggests) would be registered twice. tshark gets a
# home of its own, where the only t2.lua loaded is the one named below.
home=$(mktemp -d)
trap 'rm -f "$errors"; rm -rf "$home"' EXIT

decode() {
   HOME="$home" "$tshark" -X lua_script:"$root/tools/wireshark/t2.lua" -r "$1" \
      -Y t2 -T fields -e frame.number 2>>"$errors" | wc -l
}

synthetic=$(decode "$out/synthetic.pcap")
want=$(grep -c '^  { label = ' "$out/expected.lua")
if [ "$synthetic" -ne "$want" ]; then
   echo "smoke: synthetic.pcap decoded $synthetic of $want packets as T2" >&2
   exit 1
fi

retail=0
for pcap in "$out"/retail/*.pcap; do
   [ -e "$pcap" ] || break
   retail=$((retail + $(decode "$pcap")))
done

join=0
clients=0
if [ -f "$out/retail_join.pcap" ]; then
   join=$(decode "$out/retail_join.pcap")
   if [ "$join" -eq 0 ]; then
      echo "smoke: retail_join.pcap decoded no packets as T2" >&2
      exit 1
   fi
   # The client's data packets are read too, and say so in the Info column.
   clients=$(HOME="$home" "$tshark" -X lua_script:"$root/tools/wireshark/t2.lua" \
      -r "$out/retail_join.pcap" -Y t2 -T fields -e _ws.col.Info 2>>"$errors" \
      | grep -c '^Client data seq' || true)
   if [ "$clients" -eq 0 ]; then
      echo "smoke: retail_join.pcap decoded no client data packets as T2" >&2
      exit 1
   fi
fi

if grep -i 'lua' "$errors" >/dev/null 2>&1; then
   echo "smoke: Lua errors from Wireshark:" >&2
   grep -i 'lua' "$errors" >&2
   exit 1
fi

echo "smoke: $tshark decoded $synthetic synthetic, $retail recording and $join retail-join packets as T2 ($clients from the client)"
