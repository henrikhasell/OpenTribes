#!/usr/bin/env python3
"""Run a retail turret against a scripted target and log it on the server.

Runs against one harness pair (scripts/harness.py, slot 2 by default) on
TurretTest: Flatland with one interior (dbunk_snowblind) added, built here
from the Flatland map pack (see build_mission). Both pairs use the retail
install without TribesNext (vehicle_test.RETAIL_GAMEDATA).

    python3 scripts/turret_test.py up --server retail
    python3 scripts/turret_test.py run --case sentry_engage --server retail --out DIR
    python3 scripts/turret_test.py phase0 --server retail --out DIR      # 5 fresh runs per case
    python3 scripts/turret_test.py check DIR [--against RETAILDIR]
    python3 scripts/turret_test.py record --server retail --out DIR [--cases a,b]  # filmed runs
    python3 scripts/turret_test.py sidebyside --out DIR     # retail and OpenTribes takes side by side
    python3 scripts/turret_test.py plot --out DIR [--against DEFAULTDIR]  # their logs, tick by tick
    python3 scripts/turret_test.py down

Everything the test does to the game happens on the server's ticks, so the
result does not depend on how the server's frames fall or on the client:

- The clock. Nothing in either server calls a script once per tick, so the
  test builds a clock from two triggers (hairTrigger, tickPeriodMS 30). A
  trigger with an object in it calls onTickTrigger every second tick, from
  its own tick. A player nobody controls stands in both; a third trigger
  (gameTrigger, every third tick) makes the second hairTrigger on a tick of
  the other parity to the first, so between them they call back on every
  tick. The player recharges 1/64 of energy a tick, which numbers the ticks;
  a run whose numbers skip or repeat is void.
- The case starts on a beat of the second hairTrigger: the turret, the
  target and everything else are made inside that callback, so they tick
  after both triggers, and every later change
  (where the target is, power, shots at the turret) is made from the
  callback of the tick the case names.
- The target is a player nobody controls, moved along a path given tick by
  tick (position and velocity). It is always visible to the turret's sensor
  group (setTargetAlwaysVisMask): the sensor pass looks at a few targets a
  tick from where its last pass stopped, so when it first sees a target
  depends on how long the server has run, not on the case.

The log has one line per tick: the tick, the sim time, then the turret's
muzzle vector and point, its barrel's image state and trigger, its target,
energy, damage, damage state and power, then the target's position,
velocity, damage and state. A line "F <tick> ..." records each shot the
turret fires: the barrel, the muzzle point and vector, the projectile.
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
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import vehicle_test as vt  # noqa: E402

REPO = Path(__file__).resolve().parent.parent
MISSION = "TurretTest"
MISSION_DIR = Path.home() / ".cache/opentribes-turret-test"
TICK_MS = 32
# Objects made during a tick go into the next tick's order right after the
# object that made them (retail's ProcessList::advanceObjects, 0x602720), so
# a case started from the second hairTrigger (made last) puts everything it
# makes after both triggers: every tick is logged before any of it moves.
START_ON = os.environ.get("TT_START_ON", "B")

# The bunker: retail's dbunk_snowblind.dif. Its ground room's floor is 8.5 m
# below its origin (z 100.03 over Flatland's ground at 100).
BUNKER_FILE = "dbunk_snowblind.dif"
BUNKER_ORIGIN = (-300.0, 400.0, 108.526)

# The clock's player and triggers: far from everything the cases use.
CLOCK_PLAYER = "900 -900 100.01 0 0 1 0"
CLOCK_PLAYER2 = "906 -906 100.01 0 0 1 0"
CLOCK_BOX_POS = "890 -890 95"
CLOCK_BOX_SCALE = "20 20 20"


def build_mission() -> Path:
    """TurretTest.vl2: Flatland's mission with the bunker added."""
    MISSION_DIR.mkdir(parents=True, exist_ok=True)
    dest = MISSION_DIR / f"{MISSION}.vl2"
    with zipfile.ZipFile(vt.FLATLAND_VL2) as src:
        mis = src.read("missions/Flatland.mis").decode("latin1").replace("\r\n", "\n")
        files = {n: src.read(f"terrains/{n}") for n in ("Flatland.ter", "Flatland.nav", "Flatland.spn")}
    # The map pack holds four missions; the first is Flatland.
    mis = mis.split("//--- OBJECT WRITE END ---", 1)[0] + "//--- OBJECT WRITE END ---\n"
    mis = mis.replace("// DisplayName = Flatland", f"// DisplayName = {MISSION}", 1)
    x, y, z = BUNKER_ORIGIN
    interior = (
        "\tnew InteriorInstance(TurretTestBunker) {\n"
        f"\t\tposition = \"{x:g} {y:g} {z:g}\";\n"
        "\t\trotation = \"1 0 0 0\";\n"
        "\t\tscale = \"1 1 1\";\n"
        f"\t\tinteriorFile = \"{BUNKER_FILE}\";\n"
        "\t\tshowTerrainInside = \"0\";\n"
        "\t\tlocked = \"true\";\n"
        "\t};\n")
    assert "\tnew SimGroup(Teams) {" in mis
    mis = mis.replace("\tnew SimGroup(Teams) {", interior + "\tnew SimGroup(Teams) {", 1)
    data = mis.replace("\n", "\r\n").encode("latin1")
    if not dest.exists() or zipfile.ZipFile(dest).read(f"missions/{MISSION}.mis") != data:
        with zipfile.ZipFile(dest, "w", zipfile.ZIP_DEFLATED) as out:
            out.writestr(f"missions/{MISSION}.mis", data)
            for n, b in files.items():
                out.writestr(f"terrains/{n}", b)
    return dest


# --- server side --------------------------------------------------------------

SERVER_CODE = r"""
function ttTrigger(%db)
{
   %t = new Trigger() { dataBlock = %db; polyhedron = "0 0 0 1 0 0 0 -1 0 0 0 1";
      position = "@CLOCK_BOX_POS@"; scale = "@CLOCK_BOX_SCALE@"; rotation = "1 0 0 0"; };
   MissionCleanup.add(%t);
   return %t;
}

function ttCount()
{
   return mFloor($TT::P.getEnergyLevel() * 64 + 0.5);
}

// The clock (see the test's notes). The player first, then the triggers, so
// the player ticks before them: a trigger it is in counts from its next
// tick.
function ttClockStart()
{
   for (%i = 0; %i < 4; %i++)
   {
      %o = getWord($TT::P SPC $TT::A SPC $TT::B SPC $TT::G, %i);
      if (%o !$= "" && isObject(%o))
         %o.delete();
   }
   $TT::P = new Player() { dataBlock = LightMaleHumanArmor; };
   MissionCleanup.add($TT::P);
   $TT::P.setTransform("@CLOCK_PLAYER@");
   $TT::P.setEnergyLevel(0);
   $TT::P.setRechargeRate(0.015625);
   $TT::A = ttTrigger(hairTrigger);
   $TT::G = ttTrigger(gameTrigger);
   $TT::B = "";
   $TT::ALast = -1;
   $TT::Sync = 0;
   $TT::SyncWant = 1;
   $TT::SyncFlips = 0;
   $TT::BBad = 0;
   $TT::PSpot = 0;
   $TT::Beats = 0;
   $TT::Last = "";
   $TT::Gaps = "";
   $TT::Active = 0;
   $TT::Pending = 0;
}

function hairTrigger::onTickTrigger(%data, %trig)
{
   if (%trig == $TT::A || %trig == $TT::B)
      ttBeat(%trig);
}

package TurretTestClock
{
   function gameTrigger::onTickTrigger(%data, %trig)
   {
      if (%trig == $TT::G)
         ttSyncBeat();
      else
         Parent::onTickTrigger(%data, %trig);
   }
   function gameTrigger::onEnterTrigger(%data, %trig, %obj)
   {
      if (%trig != $TT::G)
         Parent::onEnterTrigger(%data, %trig, %obj);
   }
   function gameTrigger::onLeaveTrigger(%data, %trig, %obj)
   {
      if (%trig != $TT::G)
         Parent::onLeaveTrigger(%data, %trig, %obj);
   }
   // The turret's shots, from the tick that fires them.
   function ShapeBaseImageData::onFire(%data, %obj, %slot)
   {
      %p = Parent::onFire(%data, %obj, %slot);
      if ($TT::Active && %obj == $TT::T)
         $TT::File.writeLine("F" SPC $TT::Tick SPC %data.getName() SPC %obj.getMuzzlePoint(%slot) SPC
            %obj.getMuzzleVector(%slot) SPC (isObject(%p) ? %p.getDataBlock().getName() : "none"));
      return %p;
   }
};
activatePackage(TurretTestClock);

// Every third tick until the second hairTrigger is made on a tick of the
// parity $TT::SyncWant (0 or 1) after the first's. A player looks for
// triggers only when it has moved out of the box it last searched, so the
// player is moved 8 m to take the new trigger on its next tick. Which parity
// that puts the new trigger on depends on the order objects tick in; if it
// lands on the first's, it is dropped and made on the other parity.
function ttSyncBeat()
{
   if ($TT::Sync != 0 || $TT::ALast < 0)
      return;
   %n = ttCount();
   if (((%n - $TT::ALast) % 2) == $TT::SyncWant)
   {
      $TT::B = ttTrigger(hairTrigger);
      $TT::PSpot = !$TT::PSpot;
      $TT::P.setTransform($TT::PSpot ? "@CLOCK_PLAYER2@" : "@CLOCK_PLAYER@");
      $TT::Sync = 1;
   }
}

function ttBeat(%trig)
{
   %n = ttCount();
   if ($TT::Sync < 2)
   {
      if (%trig == $TT::A)
      {
         $TT::ALast = %n;
         if ($TT::BBad)
         {
            $TT::BBad = 0;
            $TT::B.delete();
            $TT::B = "";
         }
      }
      else if ($TT::Sync == 1 && %trig == $TT::B)
      {
         if ($TT::ALast == %n - 1)
         {
            $TT::Sync = 2;
            $TT::Last = %n;
         }
         else if ($TT::ALast == %n)
         {
            $TT::BBad = 1;
            $TT::SyncWant = !$TT::SyncWant;
            $TT::SyncFlips++;
            $TT::Sync = 0;
         }
      }
      return;
   }
   if (isObject($TT::G))
      $TT::G.delete();
   $TT::Beats++;
   if (%n != $TT::Last + 1)
      $TT::Gaps = $TT::Gaps SPC $TT::Last @ ">" @ %n;
   $TT::Last = %n;
   if ($TT::Pending && %trig == $TT::StartOn)
   {
      // The case's first tick: the counter starts again from it.
      $TT::Pending = 0;
      $TT::Active = 1;
      $TT::P.setEnergyLevel(0);
      $TT::Last = 0;
      $TT::Gaps = "";
      $TT::Tick = 0;
      ttCaseStart();
      ttLog(0);
      ttCaseTick(0);
      return;
   }
   if (!$TT::Active)
   {
      // Idle: keep the counter far from the player's full energy.
      if (%n > 1000)
      {
         $TT::P.setEnergyLevel(0);
         $TT::Last = 0;
      }
      return;
   }
   // Logged before the case acts on this tick: the target's damage still
   // holds the last tick's hits before a heal puts it back.
   $TT::Tick = %n;
   ttLog(%n);
   if (%n >= $TT::Ticks)
      ttEnd();
   else
      ttCaseTick(%n);
}

function ttArm(%file, %ticks, %startOn)
{
   // Cases start on a beat of the same trigger every time (see ttBeat).
   $TT::StartOn = %startOn $= "B" ? $TT::B : $TT::A;
   $TT::FileName = %file;
   $TT::Ticks = %ticks;
   $TT::Done = 0;
   $TT::File = new FileObject();
   $TT::File.openForWrite(%file);
   $TT::Pending = 1;
}

function ttEnd()
{
   $TT::Active = 0;
   $TT::File.close();
   $TT::File.delete();
   $TT::Done = 1;
}

function ttLabel(%o)
{
   if (%o $= "" || %o == 0 || %o == -1)
      return "none";
   if (%o == $TT::X)
      return "target";
   if (isObject(%o))
      return %o.getClassName();
   return "gone";
}

function ttLog(%t)
{
   %l = %t SPC getSimTime();
   %T = $TT::T;
   if (isObject(%T))
      %l = %l SPC %T.getMuzzleVector(0) SPC %T.getMuzzlePoint(0) SPC %T.getImageState(0) SPC
         (%T.getImageTrigger(0) ? 1 : 0) SPC ttLabel(%T.getTargetObject()) SPC %T.getEnergyLevel() SPC
         %T.getDamageLevel() SPC %T.getDamageState() SPC (%T.isPowered() ? 1 : 0);
   else
      %l = %l SPC "- - - - - - - - - - - - -";
   %X = $TT::X;
   if (isObject(%X))
      %l = %l SPC %X.getPosition() SPC %X.getVelocity() SPC %X.getDamageLevel() SPC %X.getState();
   else
      %l = %l SPC "- - - - - - - -";
   // The ELF and seeker barrel cases also log the target's energy and heat.
   if ($TT::Extra)
      %l = %l SPC (isObject(%X) ? %X.getEnergyLevel() SPC %X.getHeat() : "- -");
   %c = ClientGroup.getObject(0);
   %l = %l SPC (isObject(%c.player) ? 1 : 0);
   $TT::File.writeLine(%l);
}

// A turret on team 1, powered as a mission's or a deployed one is.
function ttMakeTurret(%db, %barrel, %xfm, %nrm, %energy)
{
   %t = new Turret() { dataBlock = %db; initialBarrel = %barrel; };
   MissionCleanup.add(%t);
   if (%nrm !$= "")
      %t.setDeployRotation(getWords(%xfm, 0, 2), %nrm);
   else
      %t.setTransform(%xfm);
   %t.team = 1;
   setTargetSensorGroup(%t.getTarget(), 1);
   %t.setSelfPowered();
   if (%energy !$= "")
      %t.setEnergyLevel(%energy);
   $TT::T = %t;
   return %t;
}

// The target: a heavy-armoured player on team 2 that no one controls, always
// visible to team 1.
function ttMakeTarget(%pos)
{
   // Heavy armour outlasts one plasma barrel hit (1.2), so a target healed
   // each tick lives through a pass.
   %p = new Player() { dataBlock = HeavyMaleHumanArmor; };
   MissionCleanup.add(%p);
   %p.setTransform(%pos SPC "0 0 1 0");
   %p.team = 2;
   createTarget(%p, 'Target', "", "", 'Player', 2, 0);
   setTargetAlwaysVisMask(%p.getTarget(), 2);
   $TT::X = %p;
   return %p;
}

// Where the case's path puts the target this tick, with its velocity; a
// heal puts its damage back to 0 after the last tick's hits.
function ttDriveTarget(%t)
{
   %X = $TT::X;
   if (!isObject(%X) || %X.getState() $= "Dead")
      return;
   if ($TT::Heal[%t])
      %X.setDamageLevel(0);
   if ($TT::TP[%t] !$= "")
   {
      %X.setTransform($TT::TP[%t] SPC "0 0 1 0");
      %X.setVelocity($TT::TV[%t]);
   }
   if ($TT::HeatV[%t] !$= "")
      %X.setHeat($TT::HeatV[%t]);
}

function ttShoot(%db, %cls, %from, %dir)
{
   %p = new (%cls)() { dataBlock = %db; initialPosition = %from; initialDirection = %dir;
      sourceObject = $TT::X; sourceSlot = 0; };
   MissionCleanup.add(%p);
}

// The engineer the deploys are made for: a player on team 1 with a client
// object that only says its team (onDeploy reads %plyr.client.team).
function ttMakeEngineer()
{
   if (!isObject($TT::EngClient))
      $TT::EngClient = new ScriptObject() { team = 1; };
   %p = new Player() { dataBlock = LightMaleHumanArmor; };
   MissionCleanup.add(%p);
   %p.setTransform("850 -850 100.01 0 0 1 0");
   %p.client = $TT::EngClient;
   %p.team = 1;
   $TT::Eng = %p;
}

// A deploy as the pack's testInvalidDeployConditions makes it, from the
// surface a ray finds (instead of the engineer's eye), with its checks in
// the same order; logged as "D <tick> <label> ...". It deploys when asked to
// and nothing rules it out.
function ttDeploy(%item, %label, %from, %to, %doIt)
{
   $MaxDeployDistance = %item.maxDeployDis;
   $MinDeployDistance = %item.minDeployDis;
   %hit = containerRayCast(%from, %to, $TypeMasks::TerrainObjectType | $TypeMasks::InteriorObjectType, 0);
   %l = "D" SPC $TT::Tick SPC %label;
   if (!%hit)
   {
      $TT::File.writeLine(%l SPC "NoSurfaceFound");
      return "";
   }
   %item.surface = getWord(%hit, 0);
   %item.surfacePt = posFromRaycast(%hit);
   %item.surfaceNrm = normalFromRaycast(%hit);
   %l = %l SPC %item.surface.getClassName() SPC %item.surfacePt SPC %item.surfaceNrm;
   if (!getTerrainAngle(%item.surfaceNrm) && %item.flatMaxDeployDis !$= "")
   {
      $MaxDeployDistance = %item.flatMaxDeployDis;
      $MinDeployDistance = %item.flatMinDeployDis;
   }
   %why = "";
   if (%item.testNoTerrainFound(%item.surface))
      %why = "NoTerrainFound";
   else if (%item.testNoInteriorFound())
      %why = "NoInteriorFound";
   else if (%item.testSlopeTooGreat(%item.surface, %item.surfaceNrm))
      %why = "SlopeTooGreat";
   else if (%item.testObjectTooClose(%item.surfacePt))
      %why = "ObjectTooClose";
   else if (%item.testTurretTooClose($TT::Eng))
      %why = "TurretTooClose";
   else if (%item.testInventoryTooClose($TT::Eng))
      %why = "InventoryTooClose";
   else if (%item.testTurretSaturation())
      %why = "TurretSaturation";
   else
   {
      %item.getInitialRotation($TT::Eng);
      %xform = %item.deployed.getDeployTransform(%item.surfacePt, %item.surfaceNrm);
      %l = %l SPC %item.deployed.getName() SPC %xform;
      if (!%item.deployed.checkDeployPos(%xform))
         %why = "ObjectTooClose";
      else if (!%item.testHavePurchase(%xform))
         %why = "SurfaceTooNarrow";
   }
   if (%why !$= "" || !%doIt)
   {
      $TT::File.writeLine(%l SPC (%why $= "" ? "ok" : %why));
      return "";
   }
   $TT::Eng.setInventory(%item.item, 1);
   $TT::Eng.mountImage(%item, $BackpackSlot);
   %t = %item.onDeploy($TT::Eng, $BackpackSlot);
   $TT::T = %t;
   $TT::File.writeLine(%l SPC "deployed" SPC %t.getDataBlock().getName() SPC %t.getTransform());
   return %t;
}

function ttClearCase()
{
   if (isObject($TT::T))
      $TT::T.delete();
   if (isObject($TT::X))
      $TT::X.delete();
   if (isObject($TT::Eng))
      $TT::Eng.delete();
   $TT::T = "";
   $TT::X = "";
   deleteVariables("$TT::TP*");
   deleteVariables("$TT::TV*");
   deleteVariables("$TT::Heal*");
   deleteVariables("$TT::HeatV*");
   $TT::Extra = 0;
}
"""


def server_code() -> str:
    return (SERVER_CODE.replace("@CLOCK_BOX_POS@", CLOCK_BOX_POS)
            .replace("@CLOCK_BOX_SCALE@", CLOCK_BOX_SCALE)
            .replace("@CLOCK_PLAYER2@", CLOCK_PLAYER2).replace("@CLOCK_PLAYER@", CLOCK_PLAYER))


# --- cases --------------------------------------------------------------------

def fmt(v: float) -> str:
    s = f"{v:.3f}".rstrip("0").rstrip(".")
    return "0" if s in ("-0", "") else s


def vec(*v: float) -> str:
    return " ".join(fmt(c) for c in v)


# A player standing on Flatland. (A target held in the air draws no fire
# from the large turret: its aim finds no lead and it holds its trigger.)
GROUND_Z = 100.01


def walk(points: list[tuple[int, float, float]], speed: float,
         z: float = GROUND_Z) -> dict[int, tuple[str, str]]:
    """A path tick by tick: from each (ticks to wait, x, y) to the next at
    `speed` m/s, standing still for the wait first. Returns {tick: (pos, vel)}."""
    out = {}
    t = 0
    for i, (wait, x, y) in enumerate(points):
        for _ in range(wait):
            out[t] = (vec(x, y, z), "0 0 0")
            t += 1
        if i + 1 == len(points):
            out[t] = (vec(x, y, z), "0 0 0")
            break
        _, nx, ny = points[i + 1]
        dist = math.hypot(nx - x, ny - y)
        steps = max(1, round(dist / (speed * TICK_MS / 1000)))
        vx, vy = (nx - x) / (steps * TICK_MS / 1000), (ny - y) / (steps * TICK_MS / 1000)
        for k in range(steps):
            f = k / steps
            out[t] = (vec(x + (nx - x) * f, y + (ny - y) * f, z), vec(vx, vy, 0))
            t += 1
    return out


# Turret kinds: datablock, barrel, attack radius (Classic's scripts), how it
# is placed (a transform, or a point and the surface normal it is deployed
# on) and its energy at the start.
OUT_SITE = (-300.0, 150.0)
KINDS = {
    "large": dict(db="TurretBaseLarge", barrel="PlasmaBarrelLarge", radius=150,
                  xfm=f"{OUT_SITE[0]:g} {OUT_SITE[1]:g} 100 0 0 1 0", nrm="", energy=150),
    "sentry": dict(db="SentryTurret", barrel="SentryTurretBarrel", radius=60,
                   xfm=f"{OUT_SITE[0]:g} {OUT_SITE[1]:g} 106 1 0 0 180", nrm="", energy=150),
    "landspike": dict(db="TurretDeployedOutdoor", barrel="DeployableOutdoorBarrel", radius=100,
                      xfm=f"{OUT_SITE[0]:g} {OUT_SITE[1]:g} 100 0 0 1 0", nrm="0 0 1", energy=60),
    "clamp_floor": dict(db="TurretDeployedFloorIndoor", barrel="DeployableIndoorBarrel", radius=60,
                        xfm=f"{OUT_SITE[0]:g} {OUT_SITE[1]:g} 100 0 0 1 0", nrm="0 0 1", energy=30),
}
# The large turret's other stock barrels.
for _barrel, _radius in (("MortarBarrelLarge", 400), ("AABarrelLarge", 200),
                         ("MissileBarrelLarge", 250), ("ELFBarrelLarge", 75)):
    KINDS[_barrel] = dict(KINDS["large"], barrel=_barrel, radius=_radius)


def engage_path(radius: float, wait: int = 30) -> tuple[dict[int, tuple[str, str]], int]:
    """Out of range; in across the turret's front; out of range to the east,
    long enough for the turret to close; back in, to stand until killed.
    Returns the path and the tick it starts to stand."""
    x0, y0 = OUT_SITE
    r = radius
    stand = (x0 + 8, y0 + min(25.0, r * 0.4))
    points = [(wait, x0 - 25, y0 + r + 15),
              (0, x0 + 15, y0 + r * 0.35),
              (0, x0 + r + 25, y0 + r * 0.35),
              (150, x0 + r + 25, y0 + r * 0.35),
              (0, *stand)]
    path = walk(points, speed=9.0)
    return path, max(path)


def case_engage(kind: str) -> tuple[str, int]:
    k = KINDS[kind]
    path, stand = engage_path(k["radius"])
    ticks = stand + 600
    lines = []
    for t in sorted(path):
        pos, v = path[t]
        lines.append(f'$TT::TP[{t}] = "{pos}"; $TT::TV[{t}] = "{v}";')
        # Healed each tick until it stands, then left to die.
        if t < stand:
            lines.append(f"$TT::Heal[{t}] = 1;")
    end_pos = path[stand][0]
    code = "\n".join(lines) + f"""
function ttCaseStart()
{{
   ttMakeTurret({k['db']}, {k['barrel']}, "{k['xfm']}", "{k['nrm']}", "{k['energy']}");
   ttMakeTarget("{path[0][0]}");
}}
function ttCaseTick(%t)
{{
   if (%t > {stand})
   {{
      $TT::TP[%t] = "{end_pos}";
      $TT::TV[%t] = "0 0 0";
   }}
   ttDriveTarget(%t);
}}
"""
    return code, ticks


def case_path(kind: str, points: list, speed: float, heat=None, extra: bool = False,
              start: str = "", tick: str = "") -> tuple[str, int]:
    """A large turret with `kind`'s barrel against a target walking `points`,
    healed until it stands at the last point, then left to die; `heat`(t)
    gives the target's heat on each tick (seeker barrels). `start` and
    `tick` add script to the case's first tick and to every tick."""
    k = KINDS[kind]
    path = walk(points, speed=speed)
    stand = max(path)
    ticks = stand + 600
    lines = path_lines(path, stand)
    if heat is not None:
        lines += [f'$TT::HeatV[{t}] = "{heat(t)}";' for t in range(ticks + 1)]
    end_pos = path[stand][0]
    code = "\n".join(lines) + f"""
function ttCaseStart()
{{
   $TT::Extra = {1 if extra else 0};
   ttMakeTurret({k['db']}, {k['barrel']}, "{k['xfm']}", "{k['nrm']}", "{k['energy']}");
   ttMakeTarget("{path[0][0]}");
   $TT::X.setEnergyLevel(110);
{start}}}
function ttCaseTick(%t)
{{
{hold_after(stand, end_pos)}   ttDriveTarget(%t);
{tick}}}
"""
    return code, ticks


def case_mortar() -> tuple[str, int]:
    """In range, across the front, inside the barrel's 40 m damage radius
    (where it must not fire), out again to stand until killed."""
    x0, y0 = OUT_SITE
    return case_path("MortarBarrelLarge",
                     [(30, x0 - 25, y0 + 160), (0, x0 + 60, y0 + 120), (0, x0 + 15, y0 + 20),
                      (150, x0 + 15, y0 + 20), (0, x0 + 10, y0 + 100)], speed=9.0, extra=True)


def case_missile() -> tuple[str, int]:
    """A hot target: in range, across, inside the 40 m minimum targeting
    distance, out again to stand until killed."""
    x0, y0 = OUT_SITE
    return case_path("MissileBarrelLarge",
                     [(30, x0 - 25, y0 + 160), (0, x0 + 60, y0 + 120), (0, x0 + 15, y0 + 20),
                      (150, x0 + 15, y0 + 20), (0, x0 + 10, y0 + 100)], speed=9.0,
                     heat=lambda t: 1, extra=True)


def case_aa() -> tuple[str, int]:
    """A hot target in range; cold for a while (the seeker barrel drops it),
    hot again; out of range to the east, long enough for the turret to close;
    back in to stand until killed."""
    x0, y0 = OUT_SITE
    return case_path("AABarrelLarge",
                     [(30, x0 - 25, y0 + 160), (0, x0 + 60, y0 + 120), (0, x0 + 230, y0 + 120),
                      (150, x0 + 230, y0 + 120), (0, x0 + 10, y0 + 100)], speed=9.0,
                     heat=lambda t: 0 if 200 <= t < 360 else 1, extra=True)


def case_elf() -> tuple[str, int]:
    """The engage path: the ELF beam drains the target's energy.

    ELFProjectileData::zapTarget (projectiles.cs) drains only a target whose
    client is on another team from the turret's, which has none: the target
    gets a client object that only says it is on team 2. Its energy is put
    back to 60 after each tick is logged, so the log shows each tick's drain
    and it never runs dry: below 1 energy the beam's health drain runs from
    a 32 ms schedule, which keeps sim time, not ticks."""
    x0, y0 = OUT_SITE
    r = KINDS["ELFBarrelLarge"]["radius"]
    return case_path("ELFBarrelLarge",
                     [(30, x0 - 25, y0 + r + 15), (0, x0 + 15, y0 + r * 0.35), (0, x0 + r + 25, y0 + r * 0.35),
                      (150, x0 + r + 25, y0 + r * 0.35), (0, x0 + 8, y0 + min(25.0, r * 0.4))], speed=9.0,
                     extra=True,
                     start="   $TT::X.client = new ScriptObject() { team = 2; };\n   $TT::X.setEnergyLevel(60);\n",
                     tick="   if (isObject($TT::X))\n      $TT::X.setEnergyLevel(60);\n")


# Where each kind is aimed at for the damage case's discs: its position
# raised to about the middle of its body.
AIM_UP = {"large": 1.0, "sentry": 0.3, "landspike": 0.6, "clamp_floor": 0.4}


def unit(dx, dy, dz):
    n = math.sqrt(dx * dx + dy * dy + dz * dz)
    return vec(dx / n, dy / n, dz / n)


def case_damage(kind: str) -> tuple[str, int]:
    """The turret fights a target that stands in range (healed each tick so
    it keeps fighting); it loses power and gets it back; then discs from the
    side drain its shield and damage it until it is disabled and destroyed."""
    k = KINDS[kind]
    x0, y0 = OUT_SITE
    tz = float(k["xfm"].split()[2])
    stand = vec(x0 + 6, y0 + min(25.0, k["radius"] * 0.4), GROUND_Z)
    shooter = (x0 - 15.0, y0 + 2.0, 101.5)
    aim = (x0, y0, tz + AIM_UP[kind])
    d = unit(aim[0] - shooter[0], aim[1] - shooter[1], aim[2] - shooter[2])
    power_off, power_on, first_shot, last_shot, every = 150, 300, 450, 1100, 12
    ticks = 1250
    code = f"""
function ttCaseStart()
{{
   ttMakeTurret({k['db']}, {k['barrel']}, "{k['xfm']}", "{k['nrm']}", "{k['energy']}");
   ttMakeTarget("{stand}");
}}
function ttCaseTick(%t)
{{
   $TT::TP[%t] = "{stand}";
   $TT::TV[%t] = "0 0 0";
   $TT::Heal[%t] = 1;
   ttDriveTarget(%t);
   if (%t == {power_off} && isObject($TT::T))
      $TT::T.clearSelfPowered();
   if (%t == {power_on} && isObject($TT::T))
      $TT::T.setSelfPowered();
   if (%t >= {first_shot} && %t <= {last_shot} && ((%t - {first_shot}) % {every}) == 0)
      ttShoot(DiscProjectile, LinearProjectile, "{vec(*shooter)}", "{d}");
}}
"""
    return code, ticks


# --- deploy cases ----------------------------------------------------------

ROOM_Z = 100.05     # a player standing on the bunker room's floor (100.026)

# A deploy test: label, ray start, ray end, and whether to deploy if it passes.
LANDSPIKE_DEPLOYS = [
    ("roof", "-295 400 130", "-295 400 115", 0),          # the bunker: not terrain
    ("open", f"{OUT_SITE[0]:g} {OUT_SITE[1]:g} 110", f"{OUT_SITE[0]:g} {OUT_SITE[1]:g} 90", 1),
    ("near", f"{OUT_SITE[0] + 10:g} {OUT_SITE[1]:g} 110", f"{OUT_SITE[0] + 10:g} {OUT_SITE[1]:g} 90", 0),
    ("engineer", "850 -850 110", "850 -850 90", 0),        # under the engineer: too close
]

CLAMP_SITES = {
    # kind: (ray start, ray end) onto the bunker room's floor, east wall, ceiling
    "floor": ("-295 400 105", "-295 400 95"),
    "wall": ("-295 400 103", "-280 400 103"),
    "ceiling": ("-295 400 103", "-295 400 115"),
}


def clamp_deploys(site: str) -> list:
    start, end = CLAMP_SITES[site]
    return [
        ("terrain", f"{OUT_SITE[0]:g} {OUT_SITE[1]:g} 110", f"{OUT_SITE[0]:g} {OUT_SITE[1]:g} 90", 0),
        (site, start, end, 1),
        ("near", "-291 407 104", "-291 407 95", 0),       # the same room: turret too close
    ]




def path_lines(path: dict, stand: int) -> list[str]:
    lines = []
    for t in sorted(path):
        pos, v = path[t]
        lines.append(f'$TT::TP[{t}] = "{pos}"; $TT::TV[{t}] = "{v}";')
        if t < stand:
            lines.append(f"$TT::Heal[{t}] = 1;")
    return lines


def hold_after(stand: int, pos: str) -> str:
    return f"""   if (%t > {stand})
   {{
      $TT::TP[%t] = "{pos}";
      $TT::TV[%t] = "0 0 0";
   }}
"""


def room_path() -> tuple[dict, int]:
    """Outside the bunker's south wall (no line of sight); in through it to
    cross the room; out through the north wall long enough for the turret to
    close; back in to stand until killed."""
    pts = [(120, -297.0, 370.0), (0, -297.0, 396.0), (0, -292.0, 405.0), (0, -292.0, 432.0),
           (150, -292.0, 432.0), (0, -299.0, 402.0)]
    path = walk(pts, speed=6.0, z=ROOM_Z)
    return path, max(path)


def case_deploy(kind: str) -> tuple[str, int]:
    """Deploy tests at several surfaces, one of them deployed; then a target
    comes by for the deployed turret to fight."""
    if kind == "landspike":
        item = "TurretOutdoorDeployableImage"
        path, stand = engage_path(100, wait=120)
        tests = LANDSPIKE_DEPLOYS
    else:
        item = "TurretIndoorDeployableImage"
        path, stand = room_path()
        tests = clamp_deploys(kind)
    calls = []
    for i, (label, a, b, do) in enumerate(tests):
        calls.append(f'   if (%t == {i + 1})\n      ttDeploy({item}, "{label}", "{a}", "{b}", {do});')
    code = "\n".join(path_lines(path, stand)) + f"""
function ttCaseStart()
{{
   ttMakeEngineer();
   ttMakeTarget("{path[0][0]}");
}}
function ttCaseTick(%t)
{{
{hold_after(stand, path[stand][0])}   ttDriveTarget(%t);
{chr(10).join(calls)}
}}
"""
    return code, stand + 600


CASES = {
    "large_engage": lambda: case_engage("large"),
    "large_damage": lambda: case_damage("large"),
    "sentry_engage": lambda: case_engage("sentry"),
    "sentry_damage": lambda: case_damage("sentry"),
    "landspike_deploy": lambda: case_deploy("landspike"),
    "landspike_damage": lambda: case_damage("landspike"),
    "clamp_floor_deploy": lambda: case_deploy("floor"),
    "clamp_wall_deploy": lambda: case_deploy("wall"),
    "clamp_ceiling_deploy": lambda: case_deploy("ceiling"),
    "clamp_damage": lambda: case_damage("clamp_floor"),
    "large_mortar_engage": case_mortar,
    "large_aa_engage": case_aa,
    "large_missile_engage": case_missile,
    "large_elf_engage": case_elf,
}


# --- running ------------------------------------------------------------------

def harness(action: str, server: str, slot: int, extra: list[str]) -> None:
    argv = [sys.executable, str(REPO / "scripts" / "harness.py"), action, "--only", server,
            "--slot", str(slot), "--mission", MISSION, "--mission-type", "Construction",
            "--vl2", str(build_mission()), *extra]
    subprocess.run(argv, check=True)


def value(pair: vt.Pair, expr: str) -> str:
    return pair.server_value(expr)


def setup(pair: vt.Pair) -> None:
    """Load the test's functions and start the clock."""
    tag = str(time.time_ns() % 1000000007)
    for _ in range(5):
        pair.server(server_code() + f"$TTLoaded = {tag};\n")
        if value(pair, "$TTLoaded") == tag:
            break
    else:
        sys.exit("the server never loaded the test functions")
    for _ in range(5):
        pair.server("ttClockStart();")
        if value(pair, "isObject($TT::P) && isObject($TT::A)") == "1":
            break
    else:
        sys.exit("the server never started the clock")
    end = time.monotonic() + 30
    while value(pair, "$TT::Sync") != "2" or int(value(pair, "$TT::Beats") or 0) < 20:
        if time.monotonic() > end:
            sys.exit(f"the clock never started (sync {value(pair, '$TT::Sync')})")
        time.sleep(0.5)
    if gaps := value(pair, "$TT::Gaps").strip():
        sys.exit(f"the clock skips ticks: {gaps}")


# Where a recording's camera stands, and what it looks at: the outdoor site
# from behind the turret (nearer for the small turrets), or the bunker room
# from its south-west corner (looking up for the ceiling).
CAMERAS = {
    "outdoor": ((-318.0, 128.0, 111.0), (-296.0, 185.0, 101.0)),
    "near": ((-308.0, 140.0, 104.5), (-297.0, 160.0, 101.5)),
    "room": ((-299.0, 395.0, 105.5), (-291.0, 405.0, 101.5)),
    "room_up": ((-299.5, 394.0, 103.0), (-293.0, 403.0, 104.5)),
}


def camera_for(case: str) -> tuple:
    if case == "clamp_ceiling_deploy":
        return CAMERAS["room_up"]
    if case.startswith("clamp_") and case.endswith("_deploy"):
        return CAMERAS["room"]
    if case.startswith(("sentry_", "landspike_", "clamp_")):
        return CAMERAS["near"]
    return CAMERAS["outdoor"]


def look_at(eye, target) -> str:
    """A transform at `eye` facing `target`: a turn about z, then a pitch.
    The engine builds the transposed matrix from an axis and angle, so the
    axis goes out negated."""
    dx, dy, dz = (t - e for t, e in zip(target, eye))
    yaw = math.atan2(dx, dy)
    pitch = math.atan2(dz, math.hypot(dx, dy))
    cz, sz = math.cos(-yaw / 2), math.sin(-yaw / 2)
    cx, sx = math.cos(pitch / 2), math.sin(pitch / 2)
    w, x, y, z = cz * cx, cz * sx, sz * sx, sz * cx
    ang = 2 * math.acos(max(-1.0, min(1.0, w)))
    sn = math.sqrt(max(1e-12, 1 - w * w))
    ax, ay, az = (x / sn, y / sn, z / sn) if sn > 1e-6 else (0.0, 0.0, 1.0)
    return f"{eye[0]:g} {eye[1]:g} {eye[2]:g} {-ax:.6f} {-ay:.6f} {-az:.6f} {ang:.6f}"


def place_camera(pair: vt.Pair, case: str) -> None:
    """Give the client an observer camera where it sees the case. The
    client never joins the game, so it has no camera of its own to move:
    the server makes one and hands it control. The game hands the client
    its own camera about 10 s after it connects and starts the match soon
    after; wait for both, or the client's camera takes control back.

    Each telnet line is short and stands alone: a %local at the top level
    of a line kills the retail server, and the OpenTribes server leaves
    what comes after a burst's first 256 bytes unread."""
    end = time.monotonic() + 90
    while value(pair, "$MatchStarted SPC (ClientGroup.getObject(0).getControlObject() != 0)") != "1 1":
        if time.monotonic() > end:
            sys.exit("the match never started")
        time.sleep(1)
    xfm = look_at(*camera_for(case))
    for _ in range(3):
        for line in ['if (!isObject($TTCam)) { $TTCam = new Camera() { dataBlock = Observer; }; '
                     'MissionCleanup.add($TTCam); }',
                     f'$TTCam.setTransform("{xfm}");',
                     '$TTCam.scopeToClient(ClientGroup.getObject(0));',
                     'ClientGroup.getObject(0).setControlObject($TTCam);',
                     'clearCenterPrint(ClientGroup.getObject(0));',
                     'clearBottomPrint(ClientGroup.getObject(0));']:
            pair.server(line, inline=True, wait=0.3)
        cam = value(pair, "$TTCam")
        if cam and value(pair, "ClientGroup.getObject(0).getControlObject()") == cam:
            break
        time.sleep(1.0)
    else:
        sys.exit("the camera did not take control")
    # The game's "Observer Fly Mode" print can come after the first clear.
    time.sleep(1.5)
    pair.server('clearBottomPrint(ClientGroup.getObject(0));', inline=True, wait=0.3)


def run_case(pair: vt.Pair, case: str, out: Path, record: Path | None = None) -> tuple[Path, str]:
    code, ticks = CASES[case]()
    recorder = None
    if record is not None:
        # The camera and the recorder start before the case loads: a loaded
        # case must be armed at once, as in the unfilmed runs.
        place_camera(pair, case)
        time.sleep(1.0)
        wid = vt.client_window(pair)
        sim0 = value(pair, "getSimTime()")
        wall0 = time.time()
        recorder = subprocess.Popen(
            ["ffmpeg", "-y", "-loglevel", "error", "-f", "x11grab", "-framerate", "25",
             "-window_id", wid, "-i", os.environ.get("DISPLAY", ":0"),
             "-c:v", "libx264", "-preset", "veryfast", "-crf", "26", "-pix_fmt", "yuv420p",
             str(record)], stdin=subprocess.PIPE)
    tag = str(time.time_ns() % 1000000007)
    for _ in range(5):
        pair.server("ttClearCase();\n" + code + f"\n$TTCaseTag = {tag};\n")
        if value(pair, "$TTCaseTag") == tag:
            break
    else:
        sys.exit("the server never took the case")
    name = f"ttest_{case}_{time.time_ns()}.log"
    pair.server(f'ttArm("{name}", {ticks}, "{START_ON}");', inline=True, wait=0.5)
    end = time.monotonic() + ticks * TICK_MS / 1000 / 0.5 + 60
    while value(pair, "$TT::Done") != "1":
        if time.monotonic() > end:
            sys.exit("the run never finished")
        time.sleep(1)
    if recorder:
        # The server's sim time at the take's two ends, which places each
        # tick's simtime in the video.
        sim1 = value(pair, "getSimTime()")
        wall1 = time.time()
        recorder.communicate(b"q", timeout=30)
        record.with_suffix(".json").write_text(json.dumps(
            {"sim0": float(sim0 or 0), "sim1": float(sim1 or 0),
             "wall0": wall0, "wall1": wall1}))
    gaps = value(pair, "$TT::Gaps").strip()
    src = vt.find_log(pair, name)
    dst = out / f"{case}.log"
    shutil.move(src, dst)
    void = []
    if gaps:
        void.append(f"the clock skipped or repeated ticks: {gaps}")
    rows = [l.split() for l in dst.read_text().splitlines() if is_tick_line(l)]
    write_csv(dst.with_suffix(".csv"), rows)
    ticks_seen = [int(r[0]) for r in rows]
    if ticks_seen != list(range(len(ticks_seen))):
        void.append("log ticks are not 0..n in order")
    if any(r[-1] == "1" for r in rows):
        void.append("the client's player joined the game during the run")
    return dst, "; ".join(void)


FIELDS = ["tick", "simtime", "mvx", "mvy", "mvz", "mpx", "mpy", "mpz", "image", "trigger", "target",
          "energy", "damage", "damage_state", "powered", "tx", "ty", "tz", "tvx", "tvy", "tvz",
          "target_damage", "target_state", "client_player"]


def is_tick_line(line: str) -> bool:
    return bool(line) and line.split(" ", 1)[0].isdigit()


EXTRA_FIELDS = FIELDS[:-1] + ["target_energy", "target_heat"] + FIELDS[-1:]


def write_csv(path: Path, rows: list[list[str]]) -> None:
    """The log's tick lines as a CSV, the words as the game printed them."""
    fields = EXTRA_FIELDS if rows and len(rows[0]) == len(EXTRA_FIELDS) else FIELDS
    with path.open("w", newline="") as f:
        w = csv.writer(f)
        w.writerow(fields)
        for r in rows:
            w.writerow(r if len(r) == len(fields) else r + [""] * (len(fields) - len(r)))


def without_clocks(path: Path) -> bytes:
    """A log or CSV with the sim time cut out: the second word of each tick
    line, or the CSV's simtime column."""
    data = path.read_bytes().replace(b"\r\n", b"\n")
    out = []
    if path.suffix == ".csv":
        for line in data.split(b"\n"):
            if line:
                w = line.split(b",")
                del w[1]
                out.append(b",".join(w))
    else:
        for line in data.split(b"\n"):
            if not line:
                continue
            w = line.split(b" ")
            if w[0].isdigit():
                del w[1]
            out.append(b" ".join(w))
    return b"\n".join(out) + b"\n"


def fresh_pair(server: str, slot: int, extra: list[str]) -> vt.Pair:
    subprocess.run([sys.executable, str(REPO / "scripts" / "harness.py"), "down", "--slot", str(slot)],
                   check=True)
    end = time.monotonic() + 300
    while vt.mem_available_gb() < 4.0:
        if time.monotonic() > end:
            sys.exit(f"only {vt.mem_available_gb():.1f} GB available; need 4 GB to start a pair")
        time.sleep(10)
    harness("up", server, slot, extra)
    pair = vt.Pair(server, slot)
    setup(pair)
    return pair


def cmd_phase0(args) -> None:
    extra = vt.harness_extra(args)
    cases = args.cases.split(",") if args.cases else list(CASES)
    for case in cases:
        case_dir = args.out / case
        case_dir.mkdir(parents=True, exist_ok=True)
        for k in range(1, args.runs + 1):
            dst = case_dir / f"run{k}.log"
            if dst.exists():
                print(f"{case} run {k}: kept {dst}", flush=True)
                continue
            for attempt in range(1, 7):
                tmp = case_dir / "tmp"
                tmp.mkdir(exist_ok=True)
                for start in range(1, 4):
                    try:
                        pair = fresh_pair(args.server, args.slot, extra)
                        src, void = run_case(pair, case, tmp)
                        break
                    except SystemExit as e:
                        with (case_dir / "restarts.txt").open("a") as f:
                            f.write(f"run {k} attempt {attempt} start {start}: {e}\n")
                        print(f"{case} run {k}: the pair failed ({e}); starting it again", flush=True)
                        for left in tmp.iterdir():
                            left.unlink()
                else:
                    sys.exit(f"{case} run {k}: the pair failed to start three times")
                if void:
                    aside = case_dir / "void"
                    aside.mkdir(exist_ok=True)
                    shutil.move(src, aside / f"run{k}_attempt{attempt}.log")
                    shutil.move(src.with_suffix(".csv"), aside / f"run{k}_attempt{attempt}.csv")
                    (aside / f"run{k}_attempt{attempt}.txt").write_text(void + "\n")
                    print(f"{case} run {k}: void, {void}; again", flush=True)
                    continue
                shutil.move(src, dst)
                shutil.move(src.with_suffix(".csv"), dst.with_suffix(".csv"))
                tmp.rmdir()
                print(f"{case} run {k}: {dst}", flush=True)
                break
            else:
                sys.exit(f"{case} run {k}: void in every attempt")
    subprocess.run([sys.executable, str(REPO / "scripts" / "harness.py"), "down", "--slot", str(args.slot)],
                   check=True)
    sys.exit(0 if check(args.out, cases, args.runs) else 1)


def first_diff(a: bytes, b: bytes) -> int:
    la, lb = a.split(b"\n"), b.split(b"\n")
    return next((i for i in range(min(len(la), len(lb))) if la[i] != lb[i]), min(len(la), len(lb))) + 1


def check(root: Path, cases: list[str], runs: int, against: Path | None = None) -> bool:
    """Per case: `runs` runs whose logs and CSVs are byte-identical once the
    sim time is cut out, every tick 0..end logged in order; with `against`,
    also identical to that folder's first run."""
    ok = True
    for case in cases:
        problems = []
        digests = {}
        nticks = 0
        for suffix in (".log", ".csv"):
            files = sorted((root / case).glob(f"run*{suffix}"))
            if len(files) != runs:
                problems.append(f"{len(files)} {suffix} runs, not {runs}")
            texts = [without_clocks(f) for f in files]
            for f, text in zip(files[1:], texts[1:]):
                if text != texts[0]:
                    problems.append(f"{f.name} differs from {files[0].name} from line {first_diff(texts[0], text)}")
            if against is not None and texts:
                ref = without_clocks(against / case / f"run1{suffix}")
                for f, text in zip(files, texts):
                    if text != ref:
                        problems.append(f"{f.name} differs from {against.name}'s from line {first_diff(ref, text)}")
            digests[suffix] = sorted({hashlib.sha256(t).hexdigest()[:16] for t in texts})
            if suffix == ".log" and files:
                ticks = [int(l.split()[0]) for l in files[0].read_text().splitlines() if is_tick_line(l)]
                nticks = len(ticks)
                if ticks != list(range(nticks)):
                    problems.append(f"{files[0].name}: ticks are not 0..{nticks - 1} in order")
        verdict = "PASS" if not problems else "FAIL"
        ok &= not problems
        print(f"{case}: {verdict}  {runs} runs, ticks 0..{nticks - 1}, sha256 without sim time: "
              f"log {' '.join(digests.get('.log', []))}  csv {' '.join(digests.get('.csv', []))}")
        for p in problems:
            print(f"   {p}")
    return ok


# --- phase 3: pictures ------------------------------------------------------

def take_tick0(take: Path) -> tuple[float, float]:
    """Where a take's tick 0 falls in its video (s), and the sim ms a second
    of the video holds: from the server's sim time at the take's two ends."""
    meta = json.loads(take.with_suffix(".json").read_text())
    rows = list(csv.DictReader(take.with_suffix(".csv").open()))
    rate = (meta["sim1"] - meta["sim0"]) / (meta["wall1"] - meta["wall0"])
    return (float(rows[0]["simtime"]) - meta["sim0"]) / rate, rate


def cmd_sidebyside(args) -> None:
    """Per case: the recorded takes of the two servers side by side (retail
    left), cut to start 1 s before tick 0 and played at sim speed."""
    out = args.out
    labels = ["Retail server", "OpenTribes server"]
    for i, text in enumerate(labels):
        subprocess.run(["magick", "-size", "640x32", "xc:#1a1a19", "-fill", "#f0efec", "-pointsize", "20",
                        "-gravity", "center", "-annotate", "+0+0", text, str(out / f"label{i}.png")],
                       check=True)
    for case in (args.cases.split(",") if args.cases else list(CASES)):
        takes = [out / f"{case}_{server}.mp4" for server in ("retail", "opentribes")]
        if not all(t.exists() for t in takes):
            continue
        _, ticks = CASES[case]()
        dur = 1.0 + ticks * TICK_MS / 1000 + 1.0
        inputs, fc = [], []
        for i, take in enumerate(takes):
            t0, rate = take_tick0(take)
            scale = rate / 1000
            inputs += ["-ss", f"{max(0.0, t0 - 1.0 / scale):.3f}", "-i", str(take),
                       "-loop", "1", "-i", str(out / f"label{i}.png")]
            fc.append(f"[{2 * i}:v]scale=640:480,setpts=(PTS-STARTPTS)*{scale:.6f}[v{i}];"
                      f"[{2 * i + 1}:v][v{i}]vstack=shortest=1[s{i}]")
        video = out / f"{case}-side-by-side.mp4"
        subprocess.run(["ffmpeg", "-y", "-loglevel", "error", *inputs, "-filter_complex",
                        ";".join(fc) + ";[s0][s1]hstack[v]", "-map", "[v]", "-t", f"{dur:.2f}",
                        "-r", "25", "-c:v", "libx264", "-preset", "slow", "-crf", "30", "-pix_fmt", "yuv420p",
                        "-movflags", "+faststart", str(video)], check=True)
        subprocess.run(["ffmpeg", "-y", "-loglevel", "error", "-ss", f"{dur / 2:.2f}", "-i", str(video),
                        "-frames:v", "1", str(out / f"{case}-poster.png")], check=True)
        print(video, flush=True)


def cmd_plot(args) -> None:
    """Per case: retail against OpenTribes, tick by tick, from a folder of
    recorded takes: the turret's aim, energy and damage, and the target. With
    --against, the OpenTribes line is that folder's <case>/run1.csv instead
    (a default-build run), drawn as <case>-graphs-default-build.png."""
    import matplotlib
    matplotlib.use("Agg")
    import matplotlib.pyplot as plt

    def load(path: Path) -> dict:
        rows = list(csv.DictReader(path.open()))

        def col(name):
            out = []
            for r in rows:
                try:
                    out.append(float(r[name]))
                except (ValueError, KeyError):
                    out.append(float("nan"))
            return out
        mvx, mvy, mvz = col("mvx"), col("mvy"), col("mvz")
        return dict(t=[int(r["tick"]) * TICK_MS / 1000 for r in rows],
                    heading=[math.degrees(math.atan2(x, y)) for x, y in zip(mvx, mvy)],
                    pitch=[math.degrees(math.asin(max(-1.0, min(1.0, z)))) if z == z else z for z in mvz],
                    energy=col("energy"), damage=col("damage"), tx=col("tx"), ty=col("ty"),
                    tdamage=col("target_damage"))

    panels = [("heading", "muzzle heading (deg)"), ("pitch", "muzzle pitch (deg)"),
              ("energy", "turret energy"), ("damage", "turret damage"), ("tdamage", "target damage"),
              ("ty", "target y (m)")]
    for case in (args.cases.split(",") if args.cases else list(CASES)):
        paths = [args.out / f"{case}_retail.csv",
                 args.against / case / "run1.csv" if args.against else args.out / f"{case}_opentribes.csv"]
        if not all(p.exists() for p in paths):
            continue
        a, b = load(paths[0]), load(paths[1])
        ot = "OpenTribes, default build" if args.against else "OpenTribes"
        fig, axes = plt.subplots(len(panels), 1, figsize=(9, 1.7 * len(panels)), sharex=True)
        for ax, (key, label) in zip(axes, panels):
            ax.plot(a["t"], a[key], "-", color="#2a78d6", linewidth=2.2, label="retail")
            ax.plot(b["t"], b[key], "--", color="#eb6834", linewidth=1.2, label=ot)
            ax.set_ylabel(label, rotation=0, ha="right", va="center", fontsize=9)
            ax.grid(True, color="#e5e5e0", linewidth=0.6)
            ax.tick_params(labelsize=8)
            for side in ("top", "right"):
                ax.spines[side].set_visible(False)
        axes[0].legend(loc="upper left", fontsize=8, frameon=False, ncol=2)
        axes[-1].set_xlabel("sim time since the case's first tick (s)")
        fig.suptitle(f"{case}: retail server vs OpenTribes server"
                     f"{' (default build)' if args.against else ''}", fontsize=11)
        fig.tight_layout(rect=(0, 0, 1, 0.985))
        png = args.out / f"{case}-graphs{'-default-build' if args.against else ''}.png"
        fig.savefig(png, dpi=90)
        plt.close(fig)
        print(png, flush=True)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("action", choices=["up", "down", "run", "phase0", "check", "mission", "record",
                                           "sidebyside", "plot"])
    parser.add_argument("dirs", nargs="*", type=Path)
    parser.add_argument("--case")
    parser.add_argument("--cases")
    parser.add_argument("--server", choices=["retail", "opentribes"], default="retail")
    parser.add_argument("--slot", type=int, default=2)
    parser.add_argument("--runs", type=int, default=5)
    parser.add_argument("--out", type=Path)
    parser.add_argument("--bin", type=Path, help="OpenTribes binary")
    parser.add_argument("--vanilla", type=Path, help="retail GameData the sandboxes are built from")
    parser.add_argument("--against", type=Path, help="check: runs must also match this folder's; "
                        "plot: draw this folder's runs as the OpenTribes line")
    args = parser.parse_args()

    if args.action == "mission":
        print(build_mission())
    elif args.action == "up":
        harness("up", args.server, args.slot, vt.harness_extra(args))
        setup(vt.Pair(args.server, args.slot))
    elif args.action == "down":
        subprocess.run([sys.executable, str(REPO / "scripts" / "harness.py"), "down", "--slot", str(args.slot)],
                       check=True)
    elif args.action == "run":
        pair = vt.Pair(args.server, args.slot)
        args.out.mkdir(parents=True, exist_ok=True)
        dst, void = run_case(pair, args.case, args.out)
        print(dst, f"(void: {void})" if void else "")
    elif args.action == "phase0":
        cmd_phase0(args)
    elif args.action == "sidebyside":
        cmd_sidebyside(args)
    elif args.action == "plot":
        cmd_plot(args)
    elif args.action == "record":
        # One run of each case with the client's window recorded, the camera
        # on the turret; the log and the csv go next to the video.
        args.out.mkdir(parents=True, exist_ok=True)
        extra = vt.harness_extra(args)
        for case in (args.cases.split(",") if args.cases else list(CASES)):
            pair = fresh_pair(args.server, args.slot, extra)
            video = args.out / f"{case}_{args.server}.mp4"
            dst, void = run_case(pair, case, args.out, record=video)
            dst.rename(args.out / f"{case}_{args.server}.log")
            dst.with_suffix(".csv").rename(args.out / f"{case}_{args.server}.csv")
            print(case, video, f"(void: {void})" if void else "", flush=True)
        subprocess.run([sys.executable, str(REPO / "scripts" / "harness.py"), "down", "--slot",
                        str(args.slot)], check=True)
    elif args.action == "check":
        root = args.dirs[0] if args.dirs else args.out
        cases = args.cases.split(",") if args.cases else sorted(p.name for p in root.iterdir() if p.is_dir())
        sys.exit(0 if check(root, cases, args.runs, args.against) else 1)


if __name__ == "__main__":
    main()
