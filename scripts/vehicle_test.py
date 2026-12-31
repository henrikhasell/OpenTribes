#!/usr/bin/env python3
"""Drive a vehicle with the retail client and log it on the server.

Runs against one harness pair (scripts/harness.py) on Flatland, Construction.
--vehicle picks the vehicle (default shrike); see VEHICLES.

    python3 scripts/vehicle_test.py up --server retail --slot 2
    python3 scripts/vehicle_test.py run --vehicle wildcat --server retail --slot 2 --runs 3 --out DIR
    python3 scripts/vehicle_test.py spread DIR             # run-to-run divergence
    python3 scripts/vehicle_test.py compare DIR_A DIR_B    # retail against OpenTribes
    python3 scripts/vehicle_test.py down --slot 2

    # Reproducibility: 5 runs of each case, each from a fresh start of the
    # pair, then a per-case PASS/FAIL (`check DIR` reruns the comparison).
    python3 scripts/vehicle_test.py phase0 --vehicle wildcat --server retail --slot 2 --out DIR
    # The same against the OpenTribes server; each of its runs must also be
    # byte-identical to retail's.
    python3 scripts/vehicle_test.py phase0 --vehicle wildcat --server opentribes --bin BIN --out OTDIR
    python3 scripts/vehicle_test.py check --vehicle wildcat OTDIR --against DIR

    # Evidence: one filmed run of each case per server (--record keeps the
    # take beside the run's CSV), then the films side by side and graphs.
    python3 scripts/vehicle_test.py phase0 --server retail --runs 1 --record --out RETAIL
    python3 scripts/vehicle_test.py sidebyside RETAIL OT --labels "Retail,OpenTribes" --out DIR
    python3 scripts/vehicle_test.py plot RETAIL OT --out DIR

Both pairs are built from the vanilla install without TribesNext
(RETAIL_GAMEDATA), unless --vanilla names another GameData.

Each run makes a new vehicle at a fixed transform and mounts the client's
player in its pilot's seat. Everything is keyed to moves, not to time:

- The server ticks its client's control object once for each move it takes
  from the client, and only then, so the vehicle's ticks are the client's
  moves however the server's frames and ticks fall. The client runs slower
  than the server ($timeScale), which would otherwise throw moves away.
- The client numbers its moves as it makes them (a move zeroes $mvYaw) and
  changes input between two moves. Inputs are held rates (throttle, keyboard
  yaw and pitch rates, the jet trigger), so every move of a segment is the
  same. A client frame of 32 ms or more can make two moves that it counts as
  one; the second flips no trigger 5 (below), and a run with such a move
  after the ramp starts is void.
- Before the vehicle exists the client turns its standing player by a fixed
  yaw on each of a few moves. A sample of that turn on the server says which
  of the player's moves was the first of it, so the server knows the
  client's number for every move it runs, makes the vehicle between two moves
  and tells the client the number of its first move.

The log has one line per tick of the vehicle. The client flips trigger 5 on
every move, and a shape calls its datablock's onTrigger from its own tick
when a move changes a trigger, so the vehicle calls back at the start of each
of its ticks; no engine or retail script reads trigger 5 for a vehicle, and
the test swallows it for the player (it would throw a mine). The pilot's
energy, zeroed when the vehicle is made and recharged by 1/64 on each of its
ticks, numbers the lines. Each line: tick, sim time, position, rotation
(axis-angle), velocity, damage, energy and damage state, as the engine
prints them; energy and damage include the next tick's recharge and repair,
which the engine applies before it calls onTrigger. A destroyed vehicle runs
no more ticks; its last line is written from onDamage in the tick that
destroyed it.
"""
import argparse
import csv
import hashlib
import json
import math
import os
import shutil
import subprocess
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

REPO = Path(__file__).resolve().parent.parent
FLATLAND_VL2 = Path.home() / ".wine/drive_c/Dynamix/Tribes2/GameData/Classic/Flatland.vl2"

# The harness's vanilla install has had TribesNext 2.0 installed into it: its
# IFC22.dll patches the running game in memory (memPatch), and runs on it fly
# differently from retail's. The test builds the install as it was without
# TribesNext, as links: TribesNext's own files left out, and each file it
# replaced taken from the .bak copy its installer kept.
VANILLA_INSTALL = Path.home() / ".wine/drive_c/Dynamix/Tribes2Vanilla/GameData"
RETAIL_GAMEDATA = Path.home() / ".cache/opentribes-retail-gamedata/GameData"
TRIBESNEXT_FILES = {
    ".cache/readme.txt", "base/t2csri.vl2", "base/t2csri_eula.txt", "console_client_discord.cs",
    "console_client_patches.cs", "curl-ca-bundle.crt", "discord_game_sdk.dll", "libcurl.dll",
    "Mssds3ds.m3d", "Mssdx7sn.m3d", "private.store", "public.store", "SDL3.dll", "soft_oal.dll",
    "uninstall_TribesNEXT.exe", "CRASHLOG.TXT",
}

# Per case: a list of (tick, inputs) segments; inputs are
# (forward, yaw rate, pitch rate, roll rate, jet). Positive yaw turns right,
# positive pitch noses down, positive roll rolls right.
TURN = 0.04
COUNTER_RATE = 1.0 / 64.0
TICK_MS = 32

# Fliers: made 10 m above Flatland's ground (z 100), facing +y, level, near
# the mission area's south edge so the fastest case stays inside it.
FLIER_SPAWN = "0 -900 110 0 0 1 0"
FLIER_CASES = {
    1: ("throttle", 320, [(0, (1, 0, 0, 0, 0))]),
    2: ("jet", 320, [(0, (1, 0, 0, 0, 1))]),
    3: ("turn", 320, [(0, (1, TURN, 0, TURN, 0))]),
    4: ("figure8", 640, [(0, (1, TURN, 0, 0, 0)), (100, (1, -TURN, 0, 0, 0)),
                         (300, (1, TURN, 0, 0, 0)), (500, (1, 0, 0, 0, 0))]),
    5: ("crash", 320, [(0, (1, 0, -0.03, 0, 1))]),
}
# Ground vehicles: made 3 m above the ground (about where a hover vehicle
# floats; the Jericho drops 1 m onto its wheels), facing +y, 300 m west of the
# inventory and vehicle stations at the middle so the long cases miss them and
# stay inside the mission area. The impact case is made 60 m up and lands at
# speed.
GROUND_SPAWN = "-300 -600 103 0 0 1 0"
GROUND_CASES = {
    1: ("throttle", 320, [(0, (1, 0, 0, 0, 0))]),
    2: ("jet", 320, [(0, (1, 0, 0, 0, 1))]),
    3: ("turn", 320, [(0, (1, TURN, 0, 0, 0))]),
    4: ("figure8", 640, [(0, (1, TURN, 0, 0, 0)), (100, (1, -TURN, 0, 0, 0)),
                         (300, (1, TURN, 0, 0, 0)), (500, (1, 0, 0, 0, 0))]),
    5: ("impact", 320, [(0, (1, 0, 0, 0, 0))]),
}
GROUND_IMPACT_SPAWN = "-300 -600 160 0 0 1 0"

# Retail's vehicles (scripts.vl2: vehicles/vehicle_*.cs): the engine class,
# the datablock and the test cases. The client's player is mounted in the
# pilot's seat (mount node 0) of each.
VEHICLES = {
    "shrike": ("FlyingVehicle", "ScoutFlyer", "flier"),
    "thundersword": ("FlyingVehicle", "BomberFlyer", "flier"),
    "havoc": ("FlyingVehicle", "HAPCFlyer", "flier"),
    "wildcat": ("HoverVehicle", "ScoutVehicle", "ground"),
    "beowulf": ("HoverVehicle", "AssaultVehicle", "ground"),
    "mpb": ("WheeledVehicle", "MobileBaseVehicle", "ground"),
}
VEHICLE = "shrike"
CASES = FLIER_CASES


def select_vehicle(name: str) -> None:
    global VEHICLE, CASES
    VEHICLE = name
    CASES = FLIER_CASES if VEHICLES[name][2] == "flier" else GROUND_CASES


def spawn_for(case: int) -> str:
    if VEHICLES[VEHICLE][2] == "flier":
        return FLIER_SPAWN
    return GROUND_IMPACT_SPAWN if case == 5 else GROUND_SPAWN


def server_code() -> str:
    cls, block, _ = VEHICLES[VEHICLE]
    # ScoutFlyer is the only vehicle datablock retail's scripts give an
    # onTrigger (weapTurretCode.cs, trigger 0); the others have none to call.
    parent = ("Parent::onTrigger(%data, %obj, %trigger, %state);" if block == "ScoutFlyer"
              else "return;")
    return (SERVER_CODE.replace("@CLASS@", cls).replace("@DATABLOCK@", block)
            .replace("@PARENT@", parent))


SERVER_CODE = r"""
function vtestStop()
{
   $VTestActive = 0;
   $VTestArming = 0;
   if (isObject($VTestFile))
   {
      $VTestFile.close();
      $VTestFile.delete();
   }
   if (isObject($VTestV))
   {
      if (isObject($VTestP) && $VTestP.getObjectMount() == $VTestV)
         $VTestP.unmount();
      $VTestV.delete();
   }
}

function vtestCount()
{
   return mFloor($VTestP.getEnergyLevel() * 64 + 0.5);
}

function vtestWrite(%t)
{
   %v = $VTestV;
   $VTestFile.writeLine(%t SPC getSimTime() SPC %v.getTransform() SPC %v.getVelocity() SPC
      %v.getDamageLevel() SPC %v.getEnergyLevel() SPC %v.getDamageState());
}

function vtestEnd()
{
   $VTestActive = 0;
   $VTestFile.close();
   $VTestFile.delete();
   $VTestDone = 1;
}

// Called at the start of each of the vehicle's ticks (see onTrigger below),
// before the tick moves it: its position, rotation and velocity are as the
// last tick left them, and the pilot, which recharges after its vehicle's
// tick, has counted that tick. Its energy and damage are a step on: the
// engine recharges and repairs a shape at the start of its tick, before it
// calls onTrigger.
function vtestLog()
{
   %t = vtestCount();
   if (%t == $VTestLast)
      return;
   $VTestLast = %t;
   vtestWrite(%t);
   if (%t >= $VTestTicks)
      vtestEnd();
}

package VehicleTest
{
   // The client flips trigger 5 on every move, and a shape calls onTrigger
   // from its own tick whenever a move changes a trigger, so the vehicle
   // calls this once on each of its ticks. No engine code reads trigger 5
   // for a vehicle, and no vehicle script does.
   function @DATABLOCK@::onTrigger(%data, %obj, %trigger, %state)
   {
      if (%trigger != 5)
         @PARENT@
      else if ($VTestActive && %obj == $VTestV)
         vtestLog();
   }

   // Trigger 5 throws a mine: the standing player must not. While it is
   // armed, its flips check that every one of its moves flipped trigger 5.
   function Armor::onTrigger(%data, %player, %triggerNum, %val)
   {
      if (%triggerNum != 5)
         Parent::onTrigger(%data, %player, %triggerNum, %val);
      else if ($VTestArming && %player == $VTestP)
         vtestFlip();
   }

   // onDamage runs inside the tick that damages the vehicle (onImpact ->
   // damageObject -> applyDamage). A destroyed vehicle's pilot runs no more
   // moves, so its last line is written here, in the tick that destroyed it:
   // the pilot's counter, read before the destruction can kill the pilot and
   // zero it, has not counted this tick yet.
   function VehicleData::onDamage(%this, %obj)
   {
      %n = vtestCount();
      Parent::onDamage(%this, %obj);
      if ($VTestActive && %obj == $VTestV && %obj.getDamageState() $= "Destroyed")
      {
         vtestWrite(%n + 1);
         vtestEnd();
      }
   }
};
activatePackage(VehicleTest);

// A move that flips no trigger is a move the client made in the same frame
// as the one before (it counted the two as one). The player recharges at the
// start of its tick, before it calls onTrigger, so its counter has counted
// this move; a step of two marks the move before as one with no flip.
function vtestFlip()
{
   %n = vtestCount();
   if ($VTestFlipAt !$= "" && %n != $VTestFlipAt + 1)
      $VTestSkips = $VTestSkips SPC (%n - 1);
   $VTestFlipAt = %n;
}

// The standing player is armed in this trigger, which calls back on the
// server's ticks (every second tick for a hairTrigger).
function hairTrigger::onTickTrigger(%data, %trig)
{
   if ($VTestArming)
      vtestArmTick();
}

function vtestTrigger()
{
   if (isObject($VTestTrig))
      $VTestTrig.delete();
   $VTestTrig = new Trigger() { dataBlock = hairTrigger; polyhedron = "0 0 0 1 0 0 0 -1 0 0 0 1";
      position = "-4096 4096 0"; scale = "8192 8192 4000"; rotation = "1 0 0 0"; };
   MissionCleanup.add($VTestTrig);
}

// The client turns its standing player by %delta on each of %ramp moves. A
// sample taken mid-turn says which of the player's moves (its energy
// counter) was the first of the turn, which ties the server's moves to the
// client's own move numbers.
function vtestArm(%ramp, %delta, %xfm, %file, %ticks)
{
   %c = ClientGroup.getObject(0);
   $VTestP = %c.player;
   %c.setControlObject($VTestP);
   $VTestP.setTransform("0 -950 101 0 0 1 0");
   $VTestP.setEnergyLevel(0);
   $VTestP.setRechargeRate(0.015625);
   $VTestRamp = %ramp;
   $VTestDelta = %delta;
   $VTestXfm = %xfm;
   $VTestFileName = %file;
   $VTestTicks = %ticks;
   $VTestMark = -1;
   $VTestFlipAt = "";
   $VTestSkips = "";
   $VTestDone = 0;
   $VTestArming = 1;
   echo("VTESTARM");
}

function vtestArmTick()
{
   %n = vtestCount();
   if ($VTestMark < 0)
   {
      %f = $VTestP.getForwardVector();
      %k = mFloor(mAbs(mAtan(getWord(%f, 0), getWord(%f, 1))) / $VTestDelta + 0.5);
      if (%k > 0 && %k < $VTestRamp)
         $VTestMark = %n - %k + 1;
      return;
   }
   // The next move is the client's ramp start + %d.
   %d = %n - $VTestMark + 2;
   if (%d >= $VTestRamp + 3)
   {
      $VTestArming = 0;
      vtestSpawn(%d);
   }
}

function vtestSpawn(%d)
{
   %c = ClientGroup.getObject(0);
   %p = $VTestP;
   $VTestFile = new FileObject();
   $VTestFile.openForWrite($VTestFileName);
   %v = new @CLASS@() { dataBlock = @DATABLOCK@; team = 1; teamBought = 1; respawn = "0"; mountable = 1; };
   MissionCleanup.add(%v);
   $VTestV = %v;
   %v.setTransform($VTestXfm);
   %v.mountObject(%p, 0);
   %p.setEnergyLevel(0);
   commandToClient(%c, 'VTestGo', %d);
   $VTestLast = 0;
   vtestWrite(0);
   $VTestActive = 1;
   echo("VTESTSPAWN v=" @ %v @ " d=" @ %d @ " mount=" @ %p.getObjectMount() @ " ctl=" @ %c.getControlObject());
}
"""

# Client side. A move zeroes $mvYaw, so a yaw too small to survive the move's
# quantisation marks each move as it is made: vtestOnMove runs once per
# move, between moves, and input set there goes out on the next move. The
# segments are keyed to these move numbers, not to time, which also makes
# them independent of the client's clock.
CLIENT_CODE = r"""
function vtestIn(%f, %yaw, %pitch, %roll, %jet)
{
   $mvForwardAction = %f;
   $mvYawRightSpeed = %yaw > 0 ? %yaw : 0;
   $mvYawLeftSpeed = %yaw < 0 ? -%yaw : 0;
   $mvPitchDownSpeed = %pitch > 0 ? %pitch : 0;
   $mvPitchUpSpeed = %pitch < 0 ? -%pitch : 0;
   $mvRollRightSpeed = %roll > 0 ? %roll : 0;
   $mvRollLeftSpeed = %roll < 0 ? -%roll : 0;
   if (($mvTriggerCount3 & 1) != %jet)
      $mvTriggerCount3++;
}

function vtestFwdOff()
{
   $mvForwardAction = 0;
}

function vtestSeg(%i)
{
   vtestIn($VTestSegF[%i], $VTestSegY[%i], $VTestSegP[%i], $VTestSegR[%i], $VTestSegJ[%i]);
}

function vtestWatch()
{
   // A frame that moves the client's clock 32 ms or more can make two moves,
   // which this counts as one (the server sees the second flip no trigger).
   // Noted to explain a void run. This runs on every millisecond of sim
   // time, so the calls of one frame share a real time and the last of them
   // has the frame's sim time.
   %r = getRealTime();
   if (%r != $VTestFrameReal)
   {
      %step = $VTestFrameSim - $VTestFrameSim0;
      if ($VTestWatching && %step >= 32 && $VTestMove >= $VTestRampAt)
         $VTestHitches = $VTestHitches SPC $VTestMove @ ":" @ %step;
      $VTestFrameSim0 = $VTestFrameSim;
      $VTestFrameReal = %r;
   }
   $VTestFrameSim = getSimTime();
   if ($mvYaw == 0)
   {
      $VTestMove++;
      $mvTriggerCount5++;
      vtestOnMove($VTestMove);
      $mvYaw = 0.0000001;
   }
   $VTestWatch = schedule(1, 0, vtestWatch);
}

function vtestOnMove(%n)
{
   if (%n == $VTestRampAt)
      vtestIn(0, $VTestDelta, 0, 0, 0);
   else if (%n == $VTestRampAt + $VTestRamp)
      vtestSeg(0);
   else if ($VTestM0 > 0)
      for (%i = 1; %i < $VTestSegs; %i++)
         if (%n == $VTestM0 + $VTestSegT[%i] - 1)
            vtestSeg(%i);
}

function vtestBegin(%ramp, %delta)
{
   $VTestRamp = %ramp;
   $VTestDelta = %delta;
   $VTestM0 = -1;
   $VTestRampAt = $VTestMove + 4;
   $VTestHitches = "";
   $VTestWatching = 1;
}

function clientCmdVTestGo(%d)
{
   $VTestM0 = $VTestRampAt + %d;
   $VTestGoTime = getRealTime();
}

function vtestWatchStart()
{
   cancel($VTestWatch);
   $VTestMove = 0;
   $mvYaw = 0.0000001;
   vtestWatch();
}
"""

# Retail's clock drops the fraction of a millisecond each frame, so under Wine
# the dedicated server runs at about 0.86 of real time and a full-speed client
# makes moves faster than the server takes them; the server's move credit
# throws the extra moves away (about one in seven): a tick with no line and
# inputs out of step. The client runs slow enough (about 7 moves a second
# against the server's 27 ticks) that the server takes every move.
#
# The Wine client sometimes holds a frame for 40-80 ms of real time (most
# often a second or so after the vehicle is made); a frame of 32 ms or more of
# the client's sim time can make two moves that it counts as one (a void
# run). At 0.4 such a frame is under 32 ms of sim time. The moves themselves
# do not depend on the time scale: the server runs one tick per move.
CLIENT_TIME_SCALE = 0.4
RAMP = 60
RAMP_DELTA = 0.02


class Pair:
    def __init__(self, server: str, slot: int):
        from harness import DEFAULT_ROOT, INSTANCES
        self.root = Path(f"{DEFAULT_ROOT}-{slot}") if slot else DEFAULT_ROOT
        ports = {i.name: i.telnet + 10 * slot for i in INSTANCES}
        if server == "retail":
            self.server_name, self.client_name = "retail-server", "retail-client-retail"
        else:
            self.server_name, self.client_name = "opentribes-server", "retail-client-opentribes"
        self.server_port = ports[self.server_name]
        self.client_port = ports[self.client_name]
        self.server_data = self.root / self.server_name / "GameData"
        self.client_data = self.root / self.client_name / "GameData"

    def _probe(self, port: int, data: Path, code: str, wait: float = 1.0, inline: bool = False) -> str:
        os.environ["TRIBES2_DIR"] = str(data)
        import importlib
        import launch
        import probe
        importlib.reload(launch)
        importlib.reload(probe)
        if inline:
            return probe.probe_inline(port, code.splitlines(), wait)
        return probe.probe_script(port, code, wait)

    def server(self, code: str, wait: float = 1.0, inline: bool = False) -> str:
        return self._probe(self.server_port, self.server_data, code, wait, inline)

    def client(self, code: str, wait: float = 1.0, inline: bool = False) -> str:
        return self._probe(self.client_port, self.client_data, code, wait, inline)

    def server_value(self, expr: str) -> str:
        out = self.server(f'echo("VTESTVAL=" @ ({expr}));', inline=True, wait=0.5)
        for line in out.splitlines():
            line = line.removeprefix("% ")
            if line.startswith("VTESTVAL="):
                return line[len("VTESTVAL="):]
        return ""


def build_retail_gamedata(install: Path = VANILLA_INSTALL, dest: Path = RETAIL_GAMEDATA) -> Path:
    """The install without TribesNext, as links to its files (see RETAIL_GAMEDATA)."""
    if dest.exists():
        shutil.rmtree(dest)
    for src_dir, dirs, files in os.walk(install):
        rel_dir = Path(src_dir).relative_to(install)
        for name in files:
            rel = rel_dir / name
            # .sdft: TribesNext's font caches; .dso, _probe_: the game's own
            # compiled scripts and old probes, which a sandbox leaves out.
            if (str(rel) in TRIBESNEXT_FILES or name.endswith((".bak", ".dso", ".sdft"))
                    or name.startswith("_probe_")):
                continue
            src = Path(src_dir) / name
            if src.with_name(name + ".bak").exists():
                src = src.with_name(name + ".bak")
            (dest / rel_dir).mkdir(parents=True, exist_ok=True)
            (dest / rel).symlink_to(src)
    return dest


def harness_extra(args) -> list[str]:
    extra = ["--bin", str(args.bin)] if args.bin else []
    # Both pairs: the OpenTribes pair's client is a retail client too.
    extra += ["--vanilla", str(args.vanilla or build_retail_gamedata())]
    return extra


def harness(action: str, server: str, slot: int, extra: list[str] = ()) -> None:
    argv = [sys.executable, str(REPO / "scripts" / "harness.py"), action, "--only", server,
            "--slot", str(slot), "--mission", "Flatland", "--mission-type", "Construction",
            "--vl2", str(FLATLAND_VL2), *extra]
    subprocess.run(argv, check=True)


def setup(pair: Pair) -> None:
    """Put the client's player on team 1 and load the test functions."""
    # An exec'd probe script is sometimes not found by the game (it scans
    # its mod paths): check each loaded and send it again if not.
    tag = str(time.time_ns() % 1000000007)
    for _ in range(5):
        pair.server(server_code() + f"$VTestLoaded = {tag};\n")
        if pair.server_value("$VTestLoaded") == tag:
            break
    else:
        sys.exit("the server never loaded the test functions")
    for _ in range(5):
        pair.client(CLIENT_CODE + f"$VTestLoaded = {tag};\n")
        if client_value(pair, "$VTestLoaded") == tag:
            break
    else:
        sys.exit("the client never loaded the test functions")
    pair.client(f"$timeScale = {CLIENT_TIME_SCALE}; vtestIn(0, 0, 0, 0, 0); vtestWatchStart();")
    for _ in range(5):
        pair.server("vtestTrigger();")
        if pair.server_value("isObject($VTestTrig)") == "1":
            break
    else:
        sys.exit("the server never made the arming trigger")


def enter_trigger(pair: Pair) -> None:
    """Make sure the client has a live player standing in the logging trigger.

    A trigger only takes an object that moves into it, so the player walks in.
    """
    if pair.server_value("isObject(ClientGroup.getObject(0).player) && "
                        "ClientGroup.getObject(0).player.getState() $= \"Move\"") != "1":
        if pair.server_value("ClientGroup.getObject(0).team") == "0":
            pair.server("serverCmdClientJoinTeam(ClientGroup.getObject(0), 1);", wait=2)
        else:
            pair.server("Game.spawnPlayer(ClientGroup.getObject(0), false);", wait=2)
        end = time.monotonic() + 30
        while pair.server_value("isObject(ClientGroup.getObject(0).player)") != "1":
            if time.monotonic() > end:
                sys.exit("the client's player never spawned")
            time.sleep(1)
    if pair.server_value("$VTestTrig.getNumObjects()") == "1":
        return
    pair.server('%c = ClientGroup.getObject(0); %c.setControlObject(%c.player); '
                '%c.player.setTransform("0 -950 102 0 0 1 0");')
    pair.client('$mvForwardAction = 1; schedule(1000, 0, vtestFwdOff);')
    end = time.monotonic() + 20
    while pair.server_value("$VTestTrig.getNumObjects()") != "1":
        if time.monotonic() > end:
            sys.exit("the player never entered the logging trigger")
        time.sleep(1)
    time.sleep(1.5)


def find_log(pair: Pair, name: str) -> Path:
    for path in pair.server_data.rglob(name):
        return path
    sys.exit(f"no log {name} under {pair.server_data}")


def client_window(pair: Pair) -> str:
    """The X window of this pair's retail client (Wine), by its process id."""
    from harness import processes_under
    pids = set(processes_under(pair.root, {pair.client_name}))
    ids = subprocess.run(["xprop", "-root", "_NET_CLIENT_LIST"], capture_output=True,
                         text=True).stdout.split("#")[-1].replace(",", " ").split()
    for wid in ids:
        info = subprocess.run(["xprop", "-id", wid, "_NET_WM_PID", "WM_CLASS"], capture_output=True,
                              text=True).stdout
        if "tribes2.exe" not in info.lower():
            continue
        for line in info.splitlines():
            if line.startswith("_NET_WM_PID") and int(line.split("=")[-1]) in pids:
                return wid
    sys.exit(f"no window for {pair.client_name}")


class Recorder:
    """ffmpeg capture of the client's window (screenShot frames are too slow)."""

    def __init__(self, pair: Pair, path: Path):
        self.pair = pair
        self.path = path
        self.proc = None

    def __enter__(self):
        wid = client_window(self.pair)
        self.proc = subprocess.Popen(
            ["ffmpeg", "-y", "-loglevel", "error", "-f", "x11grab", "-framerate", "25",
             "-window_id", wid, "-i", os.environ.get("DISPLAY", ":0"),
             "-c:v", "libx264", "-preset", "veryfast", "-crf", "26", "-pix_fmt", "yuv420p",
             str(self.path)],
            stdin=subprocess.PIPE)
        # The client's clock when the take starts, to find the vehicle's first
        # move in it afterwards.
        self.start = float(client_value(self.pair, "getRealTime()") or 0)
        return self

    def __exit__(self, *exc):
        self.proc.communicate(b"q", timeout=30)


def client_value(pair: Pair, expr: str) -> str:
    out = pair.client(f'echo("VTESTVAL=" @ ({expr}));', inline=True, wait=1.0)
    for line in out.splitlines():
        line = line.removeprefix("% ")
        if line.startswith("VTESTVAL="):
            return line[len("VTESTVAL="):]
    return ""


def run_case(pair: Pair, case: int, out: Path, record: bool = False) -> Path:
    _, ticks, segs = CASES[case]
    enter_trigger(pair)
    pair.client("vtestIn(0, 0, 0, 0, 0);")
    lines = [f"$VTestSegs = {len(segs)};"]
    for i, (t, (f, y, p, r, j)) in enumerate(segs):
        lines.append(f"$VTestSegT[{i}] = {t}; $VTestSegF[{i}] = {f}; $VTestSegY[{i}] = {y}; "
                     f"$VTestSegP[{i}] = {p}; $VTestSegR[{i}] = {r}; $VTestSegJ[{i}] = {j};")
    # A script sent to the client right after setup has been lost once,
    # leaving a run with no input: read the segments back.
    tag = str(time.time_ns() % 1000000007)
    lines.append(f"$VTestSegTag = {tag};")
    for _ in range(5):
        pair.client("\n".join(lines))
        if client_value(pair, "$VTestSegTag") == tag:
            break
    else:
        sys.exit("the client never took the case's segments")
    time.sleep(1.0)
    name = f"vtest_{case}_{time.time_ns()}.log"
    recorder = Recorder(pair, out / f"case{case}.mp4") if record else None
    if recorder:
        recorder.__enter__()
    for _ in range(5):
        pair.server(f'vtestArm({RAMP}, {RAMP_DELTA}, "{spawn_for(case)}", "{name}", {ticks});')
        if pair.server_value("$VTestArming") == "1":
            break
    else:
        sys.exit("arming failed")
    # Sent inline: a probe script is exec'd after setModPaths, which rescans
    # the game's files and holds up the client's frame for 50-80 ms, long
    # enough for two moves in one frame just as the ramp starts (a void run).
    # The tag on the same line says the call ran.
    tag = str(time.time_ns() % 1000000007)
    for _ in range(5):
        pair.client(f"vtestBegin({RAMP}, {RAMP_DELTA}); $VTestBeginTag = {tag};", inline=True)
        if client_value(pair, "$VTestBeginTag") == tag:
            break
    else:
        sys.exit("the client never began the ramp")
    end = time.monotonic() + ticks * TICK_MS / 1000 / 0.2 + 60
    while pair.server_value("$VTestDone") != "1":
        if time.monotonic() > end:
            sys.exit("the run never finished")
        time.sleep(1)
    if recorder:
        time.sleep(2)
        recorder.__exit__(None, None, None)
        go = float(client_value(pair, "$VTestGoTime") or 0)
        (out / f"case{case}.mp4.json").write_text(json.dumps(
            {"first_move_s": (go - recorder.start) / 1000.0}))
    stalls = client_value(pair, "$VTestHitches").strip()
    mark = int(pair.server_value("$VTestMark") or -1)
    skips = [int(n) for n in pair.server_value("$VTestSkips").split()]
    pair.client("$VTestWatching = 0; vtestIn(0, 0, 0, 0, 0);")
    pair.server("vtestStop();")
    src = find_log(pair, name)
    dst = out / f"case{case}.csv"
    rows = parse_log(src)
    write_csv(dst, rows)
    shutil.move(src, out / f"case{case}.log")
    # A move with no flip of trigger 5 after the ramp starts: the client made
    # two moves in one frame and counted them as one, so every input after it
    # went out a move late (and the vehicle's log misses that tick).
    void = []
    if late := [n for n in skips if n >= mark]:
        void.append(f"standing player's moves {late} (ramp from {mark}) flipped no trigger")
    ticks = [r["tick"] for r in rows]
    if missing := sorted(set(range(ticks[-1] + 1)) - set(ticks)):
        void.append(f"vehicle ticks {missing[:10]} flipped no trigger")
    if void and stalls:
        void.append(f"client frames of 32 ms or more of sim time at move:ms {stalls}")
    return dst, "; ".join(void)


# --- analysis ----------------------------------------------------------------

FIELDS = ["tick", "simtime", "x", "y", "z", "yaw", "pitch", "roll", "vx", "vy", "vz",
          "speed", "wx", "wy", "wz", "damage", "energy", "state"]


def axis_angle_to_matrix(ax, ay, az, ang):
    n = math.sqrt(ax * ax + ay * ay + az * az) or 1.0
    x, y, z = ax / n, ay / n, az / n
    c, s = math.cos(ang), math.sin(ang)
    t = 1 - c
    # Columns are the object's x (right), y (forward) and z (up) in world space.
    return [[t * x * x + c, t * x * y - s * z, t * x * z + s * y],
            [t * x * y + s * z, t * y * y + c, t * y * z - s * x],
            [t * x * z - s * y, t * y * z + s * x, t * z * z + c]]


def euler(m):
    """Yaw (heading, clockwise from +y), pitch (nose up) and roll (right wing down), degrees."""
    fx, fy, fz = m[0][1], m[1][1], m[2][1]
    rz = m[2][0]
    yaw = math.degrees(math.atan2(fx, fy))
    pitch = math.degrees(math.asin(max(-1.0, min(1.0, fz))))
    uz = m[2][2]
    roll = math.degrees(math.atan2(-rz, uz))
    return yaw, pitch, roll


def angular_velocity(m0, m1, dt):
    # R1 = dR * R0, so dR = R1 * R0^T; its skew part over dt is the world spin.
    d = [[sum(m1[i][k] * m0[j][k] for k in range(3)) for j in range(3)] for i in range(3)]
    angle = math.acos(max(-1.0, min(1.0, (d[0][0] + d[1][1] + d[2][2] - 1) / 2)))
    if angle < 1e-9:
        return 0.0, 0.0, 0.0
    k = angle / (2 * math.sin(angle) * dt)
    return (d[2][1] - d[1][2]) * k, (d[0][2] - d[2][0]) * k, (d[1][0] - d[0][1]) * k


def parse_log(path: Path) -> list[dict]:
    rows = []
    prev = None
    for line in path.read_text().splitlines():
        parts = line.split()
        if len(parts) < 15:
            continue
        tick, simtime = int(parts[0]), int(parts[1])
        x, y, z, ax, ay, az, ang = map(float, parts[2:9])
        vx, vy, vz = map(float, parts[9:12])
        damage, energy = float(parts[12]), float(parts[13])
        state = parts[14] if len(parts) > 14 else ""
        m = axis_angle_to_matrix(ax, ay, az, ang)
        yaw, pitch, roll = euler(m)
        # Spin over one tick only: a two-tick difference is an average.
        if prev and tick == prev[0] + 1:
            wx, wy, wz = angular_velocity(prev[1], m, TICK_MS / 1000)
        else:
            wx = wy = wz = math.nan
        prev = (tick, m)
        rows.append(dict(tick=tick, simtime=simtime, x=x, y=y, z=z, yaw=yaw, pitch=pitch, roll=roll,
                         vx=vx, vy=vy, vz=vz, speed=math.sqrt(vx * vx + vy * vy + vz * vz),
                         wx=wx, wy=wy, wz=wz, damage=damage, energy=energy, state=state))
    return rows


def write_csv(path: Path, rows: list[dict]) -> None:
    with path.open("w", newline="") as f:
        w = csv.DictWriter(f, fieldnames=FIELDS)
        w.writeheader()
        w.writerows(rows)


def read_csv(path: Path) -> dict[int, dict]:
    with path.open() as f:
        out = {}
        for row in csv.DictReader(f):
            out[int(row["tick"])] = {k: (row[k] if k == "state" else float(row[k])) for k in FIELDS}
        return out


NUMERIC = [f for f in FIELDS if f not in ("tick", "simtime", "state")]


def angle_diff(a, b):
    return abs((a - b + 180) % 360 - 180)


def divergence(a: dict[int, dict], b: dict[int, dict]) -> dict[str, tuple[float, int]]:
    """Max absolute difference per field over the ticks both logs have, with the tick it is at."""
    worst = {f: (0.0, -1) for f in NUMERIC}
    for t in sorted(set(a) & set(b)):
        for f in NUMERIC:
            d = angle_diff(a[t][f], b[t][f]) if f in ("yaw", "pitch", "roll") else abs(a[t][f] - b[t][f])
            if d > worst[f][0]:  # NaN (no one-tick spin) never compares greater
                worst[f] = (d, t)
    return worst


def runs_in(path: Path) -> list[Path]:
    return sorted(p for p in path.iterdir() if p.is_dir() and p.name.startswith("run"))


def first_run(root: Path, case: int) -> Path:
    """A case's first run, in a `run` folder (runN/caseC.csv) or a `phase0` one
    (caseC/run1.csv)."""
    phase0 = root / f"case{case}" / "run1.csv"
    if phase0.exists():
        return phase0
    runs = runs_in(root)
    return runs[0] / f"case{case}.csv" if runs else phase0


def cmd_spread(args) -> None:
    runs = runs_in(args.dir)
    for case in sorted(CASES):
        logs = [read_csv(r / f"case{case}.csv") for r in runs if (r / f"case{case}.csv").exists()]
        if len(logs) < 2:
            continue
        worst = {f: (0.0, -1) for f in NUMERIC}
        for i in range(len(logs)):
            for j in range(i + 1, len(logs)):
                for f, (d, t) in divergence(logs[i], logs[j]).items():
                    if d > worst[f][0]:
                        worst[f] = (d, t)
        ticks = [len(l) for l in logs]
        common = min(len(set(logs[i]) & set(logs[j]))
                     for i in range(len(logs)) for j in range(i + 1, len(logs)))
        print(f"case {case} ({CASES[case][0]}), {len(logs)} runs, samples {ticks}, "
              f"at least {common} ticks shared by each pair:")
        print("   " + "  ".join(f"{f}={d:.4g}@{t}" for f, (d, t) in worst.items()))


def cmd_compare(args) -> None:
    ra, rb = runs_in(args.a), runs_in(args.b)
    for case in sorted(CASES):
        la = [read_csv(r / f"case{case}.csv") for r in ra if (r / f"case{case}.csv").exists()]
        lb = [read_csv(r / f"case{case}.csv") for r in rb if (r / f"case{case}.csv").exists()]
        if not la or not lb:
            continue
        worst = divergence(la[0], lb[0])
        print(f"case {case} ({CASES[case][0]}), {len(set(la[0]) & set(lb[0]))} ticks shared:")
        print("   " + "  ".join(f"{f}={d:.4g}@{t}" for f, (d, t) in worst.items()))


PANELS = [("Position (m)", ["x", "y", "z"]), ("Velocity (m/s)", ["vx", "vy", "vz", "speed"]),
          ("Rotation (deg)", ["yaw", "pitch", "roll"]), ("Energy", ["energy"]), ("Damage", ["damage"])]


def cmd_plot(args) -> None:
    """One PNG per case: retail (solid blue) against OpenTribes (dashed orange) over sim time."""
    import matplotlib
    matplotlib.use("Agg")
    import matplotlib.pyplot as plt
    args.out.mkdir(parents=True, exist_ok=True)
    for case in sorted(CASES):
        fa, fb = first_run(args.a, case), first_run(args.b, case)
        if not fa.exists() or not fb.exists():
            continue
        la, lb = read_csv(fa), read_csv(fb)
        name_a, name_b = args.labels.split(",") if args.labels else ("retail", "OpenTribes")
        rows = sum(len(f) for _, f in PANELS)
        fig, axes = plt.subplots(rows, 1, figsize=(9, 1.6 * rows), sharex=True)
        i = 0
        for title, fields in PANELS:
            for f in fields:
                ax = axes[i]
                i += 1
                for log, label, color, style in ((la, name_a, "#2a78d6", "-"),
                                                 (lb, name_b, "#eb6834", "--")):
                    ts = sorted(log)
                    ax.plot([t * TICK_MS / 1000 for t in ts], [log[t][f] for t in ts],
                            style, color=color, linewidth=1.5, label=label)
                ax.set_ylabel(f, rotation=0, ha="right", va="center", fontsize=9)
                ax.grid(True, color="#e5e5e0", linewidth=0.6)
                ax.tick_params(labelsize=8)
                for side in ("top", "right"):
                    ax.spines[side].set_visible(False)
        axes[0].legend(loc="upper left", fontsize=8, frameon=False, ncol=2)
        axes[-1].set_xlabel("sim time since the vehicle's first move (s)")
        fig.suptitle(f"Case {case}: {CASES[case][0]}, {name_a} vs {name_b}", fontsize=11)
        fig.tight_layout(rect=(0, 0, 1, 0.985))
        fig.savefig(args.out / f"case{case}-graphs.png", dpi=90)
        plt.close(fig)
        print(args.out / f"case{case}-graphs.png")


def cmd_sidebyside(args) -> None:
    """Per case: the filmed runs of two folders side by side (the first left),
    each cut to start 1 s before the vehicle's first move, and a poster frame."""
    args.out.mkdir(parents=True, exist_ok=True)
    labels = args.labels.split(",") if args.labels else [args.a.name, args.b.name]
    for i, text in enumerate(labels):
        subprocess.run(["magick", "-size", "640x32", "xc:#1a1a19", "-fill", "#f0efec", "-pointsize", "20",
                        "-gravity", "center", "-annotate", "+0+0", text, str(args.out / f"label{i}.png")],
                       check=True)
    moves_per_s = CLIENT_TIME_SCALE * 1000 / TICK_MS
    for case in sorted(CASES):
        takes = [first_run(d, case).with_suffix(".mp4") for d in (args.a, args.b)]
        if not all(t.exists() for t in takes):
            continue
        rows = read_csv(first_run(args.a, case))
        dur = 1.0 + (max(rows) + 1) / moves_per_s + 2.0
        inputs = []
        for i, take in enumerate(takes):
            first = json.loads(Path(str(take) + ".json").read_text())["first_move_s"]
            inputs += ["-ss", f"{max(0.0, first - 1.0):.2f}", "-t", f"{dur:.2f}", "-i", str(take),
                       "-loop", "1", "-i", str(args.out / f"label{i}.png")]
        fc = ("[0:v]scale=640:480,setpts=PTS-STARTPTS[a];[2:v]scale=640:480,setpts=PTS-STARTPTS[b];"
              "[1:v][a]vstack=shortest=1[l];[3:v][b]vstack=shortest=1[r];[l][r]hstack[v]")
        out = args.out / f"case{case}-side-by-side.mp4"
        subprocess.run(["ffmpeg", "-y", "-loglevel", "error", *inputs, "-filter_complex", fc, "-map", "[v]",
                        "-c:v", "libx264", "-preset", "slow", "-crf", "30", "-pix_fmt", "yuv420p",
                        "-movflags", "+faststart", str(out)], check=True)
        subprocess.run(["ffmpeg", "-y", "-loglevel", "error", "-ss", f"{dur / 2:.2f}", "-i", str(out),
                        "-frames:v", "1", str(args.out / f"case{case}-poster.png")], check=True)
        print(out)


# --- phase 0: reproducibility -----------------------------------------------

def mem_available_gb() -> float:
    with open("/proc/meminfo") as f:
        for line in f:
            if line.startswith("MemAvailable:"):
                return int(line.split()[1]) / 1024 / 1024
    return 0.0


def fresh_pair(server: str, slot: int, extra: list[str]) -> Pair:
    """Stop the slot's pair and start it again from a new sandbox."""
    subprocess.run([sys.executable, str(REPO / "scripts" / "harness.py"), "down", "--slot", str(slot)],
                   check=True)
    end = time.monotonic() + 300
    while mem_available_gb() < 4.0:
        if time.monotonic() > end:
            sys.exit(f"only {mem_available_gb():.1f} GB available; need 4 GB to start a pair")
        time.sleep(10)
    harness("up", server, slot, extra)
    pair = Pair(server, slot)
    setup(pair)
    return pair


def move_film(src_dir: Path, case: int, stem: Path) -> None:
    """With --record, the take and its first-move time go beside the run's CSV."""
    for suffix in (".mp4", ".mp4.json"):
        take = src_dir / f"case{case}{suffix}"
        if take.exists():
            shutil.move(take, stem.with_name(stem.name + suffix))


def cmd_phase0(args) -> None:
    """Each run of each case from a fresh start of the pair, then the check."""
    extra = harness_extra(args)
    cases = [int(c) for c in args.cases.split(",")]
    for case in cases:
        case_dir = args.out / f"case{case}"
        case_dir.mkdir(parents=True, exist_ok=True)
        for k in range(1, args.runs + 1):
            dst = case_dir / f"run{k}.csv"
            if dst.exists():
                print(f"case {case} run {k}: kept {dst}", flush=True)
                continue
            for attempt in range(1, 13):
                tmp = case_dir / "tmp"
                tmp.mkdir(exist_ok=True)
                # A pair that fails to start (the player never spawns, a
                # probe is never loaded) gives no line of data: start it again.
                for start in range(1, 4):
                    try:
                        pair = fresh_pair(args.server, args.slot, extra)
                        src, void = run_case(pair, case, tmp, args.record)
                        break
                    except SystemExit as e:
                        with (case_dir / "restarts.txt").open("a") as f:
                            f.write(f"run {k} attempt {attempt} start {start}: {e}\n")
                        print(f"case {case} run {k}: the pair failed ({e}); starting it again", flush=True)
                        for left in tmp.iterdir():
                            left.unlink()
                else:
                    sys.exit(f"case {case} run {k}: the pair failed to start three times")
                if void:
                    # Not a result: the client made two moves in a frame, so
                    # its inputs were not the case's. Kept aside.
                    aside = case_dir / "void"
                    aside.mkdir(exist_ok=True)
                    shutil.move(src, aside / f"run{k}_attempt{attempt}.csv")
                    shutil.move(tmp / f"case{case}.log", aside / f"run{k}_attempt{attempt}.log")
                    (aside / f"run{k}_attempt{attempt}.txt").write_text(void + "\n")
                    move_film(tmp, case, aside / f"run{k}_attempt{attempt}")
                    print(f"case {case} run {k}: void, {void}; again", flush=True)
                    continue
                shutil.move(src, dst)
                shutil.move(tmp / f"case{case}.log", case_dir / f"run{k}.log")
                move_film(tmp, case, case_dir / f"run{k}")
                tmp.rmdir()
                print(f"case {case} run {k}: {dst}", flush=True)
                break
            else:
                sys.exit(f"case {case} run {k}: the client stalled in every attempt")
    subprocess.run([sys.executable, str(REPO / "scripts" / "harness.py"), "down", "--slot", str(args.slot)],
                   check=True)
    sys.exit(0 if check(args.out, cases, args.runs) else 1)


CLOCK_FIELDS = ("simtime",)


def without_clocks(path: Path) -> bytes:
    """The CSV's text with its clock columns (sim time) cut out."""
    lines = path.read_bytes().replace(b"\r\n", b"\n").split(b"\n")
    header = lines[0].decode().split(",")
    keep = [i for i, f in enumerate(header) if f not in CLOCK_FIELDS]
    return b"\n".join(b",".join(line.split(b",")[i] for i in keep) for line in lines if line)


def check(root: Path, cases: list[int], runs: int, against: Path | None = None) -> bool:
    """Per case: every run logs ticks 0..end with none missing, and the runs'
    files are byte-identical once the clock columns are cut out. With
    `against`, they must also be byte-identical to that folder's first run
    (retail against OpenTribes)."""
    ok = True
    for case in cases:
        name, ticks, _ = CASES[case]
        files = sorted((root / f"case{case}").glob("run*.csv"))
        problems = []
        if len(files) != runs:
            problems.append(f"{len(files)} runs, not {runs}")
        texts = [without_clocks(f) for f in files]
        tick_sets = []
        for f, text in zip(files, texts):
            rows = list(csv.DictReader(text.decode().splitlines()))
            got = [int(r["tick"]) for r in rows]
            tick_sets.append(got)
            if got != list(range(len(got))):
                missing = sorted(set(range(got[-1] + 1)) - set(got)) if got else []
                problems.append(f"{f.name}: ticks are not 0..{got[-1] if got else '?'} in order "
                                f"(missing {missing[:10]})")
            elif got[-1] != ticks and rows[-1]["state"] != "Destroyed":
                problems.append(f"{f.name}: ends at tick {got[-1]}, not {ticks}, and not destroyed")
        for f, text in zip(files[1:], texts[1:]):
            if text != texts[0]:
                a, b = texts[0].split(b"\n"), text.split(b"\n")
                line = next((i for i in range(min(len(a), len(b))) if a[i] != b[i]), min(len(a), len(b)))
                problems.append(f"{f.name} differs from {files[0].name} from line {line + 1}")
        if against is not None and texts:
            ref = without_clocks(first_run(against, case))
            for f, text in zip(files, texts):
                if text != ref:
                    a, b = ref.split(b"\n"), text.split(b"\n")
                    line = next((i for i in range(min(len(a), len(b))) if a[i] != b[i]), min(len(a), len(b)))
                    problems.append(f"{f.name} differs from {against.name}'s from line {line + 1}")
        digests = sorted({hashlib.sha256(t).hexdigest()[:16] for t in texts})
        span = f"ticks 0..{tick_sets[0][-1]}" if tick_sets and tick_sets[0] else "no ticks"
        verdict = "PASS" if not problems else "FAIL"
        ok &= not problems
        print(f"case {case} ({name}): {verdict}  {len(files)} runs, {span}, "
              f"sha256 without sim time: {' '.join(digests)}")
        for problem in problems:
            print(f"   {problem}")
    return ok


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("action", choices=["up", "down", "run", "phase0", "check", "spread", "compare", "plot",
                                           "sidebyside"])
    parser.add_argument("dirs", nargs="*", type=Path)
    parser.add_argument("--vehicle", choices=sorted(VEHICLES), default="shrike")
    parser.add_argument("--server", choices=["retail", "opentribes"], default="retail")
    parser.add_argument("--slot", type=int, default=2)
    parser.add_argument("--runs", type=int, default=5)
    parser.add_argument("--cases", default="1,2,3,4,5")
    parser.add_argument("--out", type=Path)
    parser.add_argument("--bin", type=Path, help="OpenTribes binary for `up`")
    parser.add_argument("--vanilla", type=Path,
                        help="retail GameData the sandboxes are built from (harness.py --vanilla)")
    parser.add_argument("--record", action="store_true", help="film the client's window for each case")
    parser.add_argument("--labels", help="sidebyside, plot: the two folders' names, comma-separated")
    parser.add_argument("--against", type=Path, help="check: the runs must also match this folder's")
    args = parser.parse_args()
    select_vehicle(args.vehicle)

    if args.action == "up":
        harness("up", args.server, args.slot, harness_extra(args))
    elif args.action == "down":
        subprocess.run([sys.executable, str(REPO / "scripts" / "harness.py"), "down", "--slot", str(args.slot)],
                       check=True)
    elif args.action == "run":
        pair = Pair(args.server, args.slot)
        setup(pair)
        cases = [int(c) for c in args.cases.split(",")]
        args.out.mkdir(parents=True, exist_ok=True)
        for n in range(args.runs):
            run_dir = args.out / f"run{n}"
            run_dir.mkdir(exist_ok=True)
            for case in cases:
                dst, void = run_case(pair, case, run_dir, args.record)
                print(f"run {n} case {case}: {dst}" + (f" (void: {void})" if void else ""), flush=True)
    elif args.action == "phase0":
        cmd_phase0(args)
    elif args.action == "check":
        root = args.dirs[0] if args.dirs else args.out
        sys.exit(0 if check(root, [int(c) for c in args.cases.split(",")], args.runs, args.against) else 1)
    elif args.action == "spread":
        args.dir = args.dirs[0]
        cmd_spread(args)
    elif args.action == "compare":
        args.a, args.b = args.dirs
        cmd_compare(args)
    elif args.action == "plot":
        args.a, args.b = args.dirs
        cmd_plot(args)
    elif args.action == "sidebyside":
        args.a, args.b = args.dirs
        cmd_sidebyside(args)


if __name__ == "__main__":
    main()
