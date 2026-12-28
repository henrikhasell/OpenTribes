#!/usr/bin/env python3
"""Fly a Shrike (ScoutFlyer) with the retail client and log it on the server.

Runs against one harness pair (scripts/harness.py) on Flatland, Construction:

    python3 scripts/shrike_test.py up --server retail --slot 2
    python3 scripts/shrike_test.py run --server retail --slot 2 --runs 3 --out DIR
    python3 scripts/shrike_test.py spread DIR             # run-to-run divergence
    python3 scripts/shrike_test.py compare DIR_A DIR_B    # retail against OpenTribes
    python3 scripts/shrike_test.py down --slot 2

Each run makes a new Shrike at a fixed transform and mounts the client's
player in it. Everything is keyed to moves, not to time:

- The client runs slower than the server ($timeScale), so the server runs
  each of its moves on a tick of its own as it arrives. A client faster than
  its server would be held back on a queue whose depth depends on timing.
- The client numbers its moves as it makes them (a move zeroes $mvYaw) and
  changes input between two moves. Inputs are held rates (throttle, keyboard
  yaw and pitch rates, the jet trigger), so every move of a segment is the
  same.
- Before the Shrike exists the client turns its standing player by a fixed
  yaw on each of a few moves. A sample of that turn on the server says which
  of the player's moves was the first of it, so the server knows the
  client's number for every move it runs, makes the Shrike between two moves
  and tells the client the number of its first move.

The log is keyed to the Shrike's ticks: the pilot's energy is zeroed when
the Shrike is made and recharges by 1/64 each tick the pilot runs, which is
once per move it hands the Shrike. A trigger the pilot stands in calls back
on the server's ticks (a dedicated server's frames are too far apart for a
schedule), and each call writes one line: tick, sim time, position,
rotation (axis-angle), velocity, damage, energy and damage state. A retail
server runs two ticks in some frames, so its log skips ticks; comparisons
use the ticks both logs have.
"""
import argparse
import csv
import json
import math
import os
import subprocess
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

REPO = Path(__file__).resolve().parent.parent
FLATLAND_VL2 = Path.home() / ".wine/drive_c/Dynamix/Tribes2/GameData/Classic/Flatland.vl2"

# Spawn: 10 m above Flatland's ground (z 100), facing +y, level, near the
# mission area's south edge so the fastest case stays inside it.
SPAWN = "0 -900 110 0 0 1 0"
COUNTER_RATE = 1.0 / 64.0
TICK_MS = 32

# Per case: a list of (tick, inputs) segments; inputs are
# (forward, yaw rate, pitch rate, roll rate, jet). Positive yaw turns right,
# positive pitch noses down, positive roll rolls right.
TURN = 0.04
CASES = {
    1: ("throttle", 320, [(0, (1, 0, 0, 0, 0))]),
    2: ("jet", 320, [(0, (1, 0, 0, 0, 1))]),
    3: ("turn", 320, [(0, (1, TURN, 0, TURN, 0))]),
    4: ("figure8", 640, [(0, (1, TURN, 0, 0, 0)), (100, (1, -TURN, 0, 0, 0)),
                         (300, (1, TURN, 0, 0, 0)), (500, (1, 0, 0, 0, 0))]),
    5: ("crash", 320, [(0, (1, 0, -0.03, 0, 1))]),
}

SERVER_CODE = r"""
function shrikeStop()
{
   $ShrikeActive = 0;
   $ShrikeArming = 0;
   if (isObject($ShrikeFile))
   {
      $ShrikeFile.close();
      $ShrikeFile.delete();
   }
   if (isObject($ShrikeV))
   {
      if (isObject($ShrikeP) && $ShrikeP.getObjectMount() == $ShrikeV)
         $ShrikeP.unmount();
      $ShrikeV.delete();
   }
}

function shrikeCount()
{
   return mFloor($ShrikeP.getEnergyLevel() * 64 + 0.5);
}

function shrikeLog()
{
   %v = $ShrikeV;
   %t = shrikeCount();
   %on = isObject(%v) && $ShrikeP.getObjectMount() == %v;
   // Once the pilot is out (the Shrike destroyed), its counter is no clock:
   // its death can zero it. The last line takes the tick onDamage saw.
   if (!%on && $ShrikeDeadTick !$= "")
      %t = $ShrikeDeadTick;
   if (isObject(%v) && (%t != $ShrikeLast || !%on))
   {
      $ShrikeLast = %t;
      $ShrikeFile.writeLine(%t SPC getSimTime() SPC %v.getTransform() SPC %v.getVelocity() SPC
         %v.getDamageLevel() SPC %v.getEnergyLevel() SPC %v.getDamageState());
   }
   if (%t >= $ShrikeTicks || !%on)
   {
      $ShrikeActive = 0;
      $ShrikeFile.close();
      $ShrikeFile.delete();
      $ShrikeDone = 1;
   }
}

// Notes the tick the Shrike is destroyed in. onDamage runs inside the tick
// that damages it (onImpact -> damageObject -> applyDamage); the pilot's
// counter is read before the destruction can kill the pilot and zero it,
// and the pilot recharges after its Shrike ticks, so the tick is one on.
package ShrikeTest
{
   function VehicleData::onDamage(%this, %obj)
   {
      %n = shrikeCount();
      Parent::onDamage(%this, %obj);
      if (%obj == $ShrikeV && $ShrikeDeadTick $= "" && %obj.getDamageState() $= "Destroyed")
         $ShrikeDeadTick = %n + 1;
   }
};
activatePackage(ShrikeTest);

// The pilot stands in this trigger, which calls back on the server's ticks:
// a dedicated server's frames are too far apart for a schedule to see each.
function hairTrigger::onTickTrigger(%data, %trig)
{
   if ($ShrikeActive)
      shrikeLog();
   else if ($ShrikeArming)
      shrikeArmTick();
}

function shrikeTrigger()
{
   if (isObject($ShrikeTrig))
      $ShrikeTrig.delete();
   $ShrikeTrig = new Trigger() { dataBlock = hairTrigger; polyhedron = "0 0 0 1 0 0 0 -1 0 0 0 1";
      position = "-4096 4096 0"; scale = "8192 8192 4000"; rotation = "1 0 0 0"; };
   MissionCleanup.add($ShrikeTrig);
}

// The client turns its standing player by %delta on each of %ramp moves. A
// sample taken mid-turn says which of the player's moves (its energy
// counter) was the first of the turn, which ties the server's moves to the
// client's own move numbers.
function shrikeArm(%ramp, %delta, %xfm, %file, %ticks)
{
   %c = ClientGroup.getObject(0);
   $ShrikeP = %c.player;
   %c.setControlObject($ShrikeP);
   $ShrikeP.setTransform("0 -950 101 0 0 1 0");
   $ShrikeP.setEnergyLevel(0);
   $ShrikeP.setRechargeRate(0.015625);
   $ShrikeRamp = %ramp;
   $ShrikeDelta = %delta;
   $ShrikeXfm = %xfm;
   $ShrikeFileName = %file;
   $ShrikeTicks = %ticks;
   $ShrikeMark = -1;
   $ShrikeDone = 0;
   $ShrikeDeadTick = "";
   $ShrikeArming = 1;
   echo("SHRIKEARM");
}

function shrikeArmTick()
{
   %n = shrikeCount();
   if ($ShrikeMark < 0)
   {
      %f = $ShrikeP.getForwardVector();
      %k = mFloor(mAbs(mAtan(getWord(%f, 0), getWord(%f, 1))) / $ShrikeDelta + 0.5);
      if (%k > 0 && %k < $ShrikeRamp)
         $ShrikeMark = %n - %k + 1;
      return;
   }
   // The next move is the client's ramp start + %d.
   %d = %n - $ShrikeMark + 2;
   if (%d >= $ShrikeRamp + 3)
   {
      $ShrikeArming = 0;
      shrikeSpawn(%d);
   }
}

function shrikeSpawn(%d)
{
   %c = ClientGroup.getObject(0);
   %p = $ShrikeP;
   $ShrikeLast = -1;
   $ShrikeFile = new FileObject();
   $ShrikeFile.openForWrite($ShrikeFileName);
   %v = new FlyingVehicle() { dataBlock = ScoutFlyer; team = 1; teamBought = 1; respawn = "0"; mountable = 1; };
   MissionCleanup.add(%v);
   $ShrikeV = %v;
   %v.setTransform($ShrikeXfm);
   %v.mountObject(%p, 0);
   %p.setEnergyLevel(0);
   commandToClient(%c, 'ShrikeGo', %d);
   $ShrikeActive = 1;
   shrikeLog();
   echo("SHRIKESPAWN v=" @ %v @ " d=" @ %d @ " mount=" @ %p.getObjectMount() @ " ctl=" @ %c.getControlObject());
}
"""

# Client side. A move zeroes $mvYaw, so a yaw too small to survive the move's
# quantisation marks each move as it is made: shrikeOnMove runs once per
# move, between moves, and input set there goes out on the next move. The
# segments are keyed to these move numbers, not to time, which also makes
# them independent of the client's clock.
CLIENT_CODE = r"""
function shrikeIn(%f, %yaw, %pitch, %roll, %jet)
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

function shrikeFwdOff()
{
   $mvForwardAction = 0;
}

function shrikeSeg(%i)
{
   shrikeIn($ShrikeSegF[%i], $ShrikeSegY[%i], $ShrikeSegP[%i], $ShrikeSegR[%i], $ShrikeSegJ[%i]);
}

function shrikeWatch()
{
   if ($mvYaw == 0)
   {
      $ShrikeMove++;
      shrikeOnMove($ShrikeMove);
      $mvYaw = 0.0000001;
   }
   $ShrikeWatch = schedule(1, 0, shrikeWatch);
}

function shrikeOnMove(%n)
{
   if (%n == $ShrikeRampAt)
      shrikeIn(0, $ShrikeDelta, 0, 0, 0);
   else if (%n == $ShrikeRampAt + $ShrikeRamp)
      shrikeSeg(0);
   else if ($ShrikeM0 > 0)
      for (%i = 1; %i < $ShrikeSegs; %i++)
         if (%n == $ShrikeM0 + $ShrikeSegT[%i] - 1)
            shrikeSeg(%i);
}

function shrikeBegin(%ramp, %delta)
{
   $ShrikeRamp = %ramp;
   $ShrikeDelta = %delta;
   $ShrikeM0 = -1;
   $ShrikeRampAt = $ShrikeMove + 4;
}

function clientCmdShrikeGo(%d)
{
   $ShrikeM0 = $ShrikeRampAt + %d;
   $ShrikeGoTime = getRealTime();
}

function shrikeWatchStart()
{
   cancel($ShrikeWatch);
   $ShrikeMove = 0;
   $mvYaw = 0.0000001;
   shrikeWatch();
}
"""

# The client runs slower than either server (and well below the retail
# server's 0.83 of real time), so every move it makes is run by the server
# on its own tick: a server with moves in hand runs one per
# tick, so a client faster than the server would run behind it on a queue
# whose length depends on timing.
CLIENT_TIME_SCALE = float(os.environ.get("SHRIKE_TIME_SCALE", "0.6"))  # lower it for a server under a debugger
RAMP = 20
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
        out = self.server(f'echo("SHRIKEVAL=" @ ({expr}));', inline=True, wait=0.5)
        for line in out.splitlines():
            line = line.removeprefix("% ")
            if line.startswith("SHRIKEVAL="):
                return line[len("SHRIKEVAL="):]
        return ""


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
        pair.server(SERVER_CODE + f"$ShrikeLoaded = {tag};\n")
        if pair.server_value("$ShrikeLoaded") == tag:
            break
    else:
        sys.exit("the server never loaded the test functions")
    for _ in range(5):
        pair.client(CLIENT_CODE + f"$ShrikeLoaded = {tag};\n")
        if client_value(pair, "$ShrikeLoaded") == tag:
            break
    else:
        sys.exit("the client never loaded the test functions")
    pair.client(f"$timeScale = {CLIENT_TIME_SCALE}; shrikeIn(0, 0, 0, 0, 0); shrikeWatchStart();")
    # One move per packet, so the server's samples (one per server tick) see
    # most of the Shrike's ticks rather than every other one.
    pair.client("$pref::Net::PacketRateToServer = 32; $pref::Net::PacketSize = 450; "
                "ServerConnection.checkMaxRate();")
    for _ in range(5):
        pair.server("shrikeTrigger();")
        if pair.server_value("isObject($ShrikeTrig)") == "1":
            break
    # The first run after a fresh setup once lost its first segment; give the
    # client's move counter time to settle before anything is keyed to it.
    time.sleep(3)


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
    if pair.server_value("$ShrikeTrig.getNumObjects()") == "1":
        return
    pair.server('%c = ClientGroup.getObject(0); %c.setControlObject(%c.player); '
                '%c.player.setTransform("0 -950 102 0 0 1 0");')
    pair.client('$mvForwardAction = 1; schedule(1000, 0, shrikeFwdOff);')
    end = time.monotonic() + 20
    while pair.server_value("$ShrikeTrig.getNumObjects()") != "1":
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
        # The client's clock when the take starts, to find the Shrike's first
        # move in it afterwards.
        self.start = float(client_value(self.pair, "getRealTime()") or 0)
        return self

    def __exit__(self, *exc):
        self.proc.communicate(b"q", timeout=30)


def client_value(pair: Pair, expr: str) -> str:
    out = pair.client(f'echo("SHRIKEVAL=" @ ({expr}));', inline=True, wait=1.0)
    for line in out.splitlines():
        line = line.removeprefix("% ")
        if line.startswith("SHRIKEVAL="):
            return line[len("SHRIKEVAL="):]
    return ""


def run_case(pair: Pair, case: int, out: Path, record: bool = False) -> Path:
    _, ticks, segs = CASES[case]
    enter_trigger(pair)
    pair.client("shrikeIn(0, 0, 0, 0, 0);")
    lines = [f"$ShrikeSegs = {len(segs)};"]
    for i, (t, (f, y, p, r, j)) in enumerate(segs):
        lines.append(f"$ShrikeSegT[{i}] = {t}; $ShrikeSegF[{i}] = {f}; $ShrikeSegY[{i}] = {y}; "
                     f"$ShrikeSegP[{i}] = {p}; $ShrikeSegR[{i}] = {r}; $ShrikeSegJ[{i}] = {j};")
    # A script sent to the client right after setup has been lost once,
    # leaving a run with no input: read the segments back.
    tag = str(time.time_ns() % 1000000007)
    lines.append(f"$ShrikeSegTag = {tag};")
    for _ in range(5):
        pair.client("\n".join(lines))
        if client_value(pair, "$ShrikeSegTag") == tag:
            break
    else:
        sys.exit("the client never took the case's segments")
    time.sleep(1.0)
    name = f"shrike_{case}_{time.time_ns()}.log"
    recorder = Recorder(pair, out / f"case{case}.mp4") if record else None
    if recorder:
        recorder.__enter__()
    for _ in range(5):
        pair.server(f'shrikeArm({RAMP}, {RAMP_DELTA}, "{SPAWN}", "{name}", {ticks});')
        if pair.server_value("$ShrikeArming") == "1":
            break
    else:
        sys.exit("arming failed")
    pair.client(f"shrikeBegin({RAMP}, {RAMP_DELTA});")
    end = time.monotonic() + ticks * TICK_MS / 1000 / (CLIENT_TIME_SCALE * 0.9) + 40
    while pair.server_value("$ShrikeDone") != "1":
        if time.monotonic() > end:
            sys.exit("the run never finished")
        time.sleep(1)
    if recorder:
        time.sleep(2)
        recorder.__exit__(None, None, None)
        go = float(client_value(pair, "$ShrikeGoTime") or 0)
        (out / f"case{case}.mp4.json").write_text(json.dumps(
            {"first_move_s": (go - recorder.start) / 1000.0}))
    pair.client("shrikeIn(0, 0, 0, 0, 0);")
    pair.server("shrikeStop();")
    src = find_log(pair, name)
    dst = out / f"case{case}.csv"
    write_csv(dst, parse_log(src))
    src.unlink()
    return dst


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
    ra, rb = runs_in(args.a), runs_in(args.b)
    args.out.mkdir(parents=True, exist_ok=True)
    for case in sorted(CASES):
        fa, fb = ra[0] / f"case{case}.csv", rb[0] / f"case{case}.csv"
        if not fa.exists() or not fb.exists():
            continue
        la, lb = read_csv(fa), read_csv(fb)
        rows = sum(len(f) for _, f in PANELS)
        fig, axes = plt.subplots(rows, 1, figsize=(9, 1.6 * rows), sharex=True)
        i = 0
        for title, fields in PANELS:
            for f in fields:
                ax = axes[i]
                i += 1
                for log, label, color, style in ((la, "retail", "#2a78d6", "-"),
                                                 (lb, "OpenTribes", "#eb6834", "--")):
                    ts = sorted(log)
                    ax.plot([t * TICK_MS / 1000 for t in ts], [log[t][f] for t in ts],
                            style, color=color, linewidth=1.5, label=label)
                ax.set_ylabel(f, rotation=0, ha="right", va="center", fontsize=9)
                ax.grid(True, color="#e5e5e0", linewidth=0.6)
                ax.tick_params(labelsize=8)
                for side in ("top", "right"):
                    ax.spines[side].set_visible(False)
        axes[0].legend(loc="upper left", fontsize=8, frameon=False, ncol=2)
        axes[-1].set_xlabel("sim time since the Shrike's first move (s)")
        fig.suptitle(f"Case {case}: {CASES[case][0]}, retail vs OpenTribes server", fontsize=11)
        fig.tight_layout(rect=(0, 0, 1, 0.985))
        fig.savefig(args.out / f"case{case}-graphs.png", dpi=90)
        plt.close(fig)
        print(args.out / f"case{case}-graphs.png")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("action", choices=["up", "down", "run", "spread", "compare", "plot"])
    parser.add_argument("dirs", nargs="*", type=Path)
    parser.add_argument("--server", choices=["retail", "opentribes"], default="retail")
    parser.add_argument("--slot", type=int, default=2)
    parser.add_argument("--runs", type=int, default=3)
    parser.add_argument("--cases", default="1,2,3,4,5")
    parser.add_argument("--out", type=Path)
    parser.add_argument("--bin", type=Path, help="OpenTribes binary for `up`")
    parser.add_argument("--record", action="store_true", help="film the client's window for each case")
    args = parser.parse_args()

    if args.action == "up":
        extra = ["--bin", str(args.bin)] if args.bin else []
        harness("up", args.server, args.slot, extra)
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
                dst = run_case(pair, case, run_dir, args.record)
                print(f"run {n} case {case}: {dst}", flush=True)
    elif args.action == "spread":
        args.dir = args.dirs[0]
        cmd_spread(args)
    elif args.action == "compare":
        args.a, args.b = args.dirs
        cmd_compare(args)
    elif args.action == "plot":
        args.a, args.b = args.dirs
        cmd_plot(args)


if __name__ == "__main__":
    main()
