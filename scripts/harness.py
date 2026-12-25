#!/usr/bin/env python3
"""Start a retail and an OpenTribes dedicated server, each with a retail client.

    retail server      (Tribes2.exe -dedicated)  game port 28001, telnet 2330
      retail client    "Retail Server"                          telnet 2331
    OpenTribes server  (OpenTribes -dedicated)   game port 28000, telnet 2332
      retail client    "OpenTribes Server"                      telnet 2333

Every process runs in its own sandbox GameData under --root. A sandbox is the
vanilla install (no TribesNext QoL patch) linked file by file, with its own
copies of the prefs. The installs are never written to. Both servers run
Firestorm CTF; --mission and --mission-type pick another, and --vl2 links in a
map pack the vanilla install lacks.
Clients run windowed at 800x600. Vanilla allows one retail client per Wine
session, so the OpenTribes pair's client runs in a second Wine prefix made
under --root on first use. Player names are cut to 16 characters by the game
(retail and OpenTribes alike), so "OpenTribes Server" shows as "OpenTribes Serve".

    python3 scripts/harness.py up            # both pairs
    python3 scripts/harness.py up --only retail
    python3 scripts/harness.py status
    python3 scripts/harness.py down [--only opentribes]

--slot N runs a separate copy beside slot 0: ports moved up by 10*N, its own
root (~/.cache/opentribes-harness-N) and a Wine prefix for each client. --bin
picks the OpenTribes binary, e.g. a saved "before" build.
"""
import argparse
import os
import shutil
import signal
import socket
import subprocess
import sys
import time
from dataclasses import dataclass
from pathlib import Path
from typing import Optional

REPO = Path(__file__).resolve().parent.parent
WINE_C = Path.home() / ".wine/drive_c/Dynamix"
DEFAULT_VANILLA = WINE_C / "Tribes2Vanilla/GameData"
DEFAULT_ROOT = Path.home() / ".cache/opentribes-harness"
SHADERS = REPO / "My Projects/OpenTribes/game/shaders"

# Written by the game, so each sandbox needs its own copy, not a link.
COPIED_DIRS = ("Classic/prefs", "base/prefs", "prefs")
COPIED_SUFFIXES = (".ml",)
# Left out of sandboxes: other tools' files in the shared install.
SKIPPED_NAMES = ("OpenTribes", "shaders", "console.log")
SKIPPED_PREFIXES = ("_probe_",)
SKIPPED_SUFFIXES = (".dso",)


@dataclass
class Instance:
    name: str
    pair: str  # "retail" or "opentribes"
    engine: str  # launch.py mode
    telnet: int
    server: bool
    game_port: Optional[int] = None  # servers
    player: Optional[str] = None  # clients
    joins: Optional[str] = None  # clients: the server instance's name
    # Vanilla Tribes2.exe quits at start if another client runs under the same
    # wineserver, so the second retail client gets a Wine prefix of its own.
    own_prefix: bool = False


INSTANCES = [
    Instance("retail-server", "retail", "retail", 2330, True, game_port=28001),
    Instance("retail-client-retail", "retail", "retail", 2331, False,
             player="Retail Server", joins="retail-server"),
    Instance("opentribes-server", "opentribes", "opentribes", 2332, True, game_port=28000),
    Instance("retail-client-opentribes", "opentribes", "retail", 2333, False,
             player="OpenTribes Server", joins="opentribes-server", own_prefix=True),
]
BY_NAME = {i.name: i for i in INSTANCES}


def log(msg: str) -> None:
    print(f"[harness] {msg}", file=sys.stderr, flush=True)


def local_ip() -> str:
    if address := os.environ.get("TRIBES2_LOCAL_IP"):
        return address
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
        s.connect(("1.1.1.1", 80))
        return s.getsockname()[0]


def tcp_listening(port: int) -> bool:
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as s:
        s.settimeout(0.5)
        return s.connect_ex(("127.0.0.1", port)) == 0


def udp_bound(port: int) -> bool:
    out = subprocess.run(["ss", "-uanH"], capture_output=True, text=True).stdout
    return any(line.split()[3].endswith(f":{port}") for line in out.splitlines() if len(line.split()) > 3)


def telnet_eval(port: int, expr: str, timeout: float = 3.0) -> Optional[str]:
    """Echo a console expression over telnet and return its value."""
    tag = f"HARNESS{os.getpid()}"
    try:
        with socket.create_connection(("127.0.0.1", port), timeout=timeout) as s:
            s.sendall(f'rw\r\necho("{tag}=" @ ({expr}));\r\n'.encode())
            data = b""
            end = time.monotonic() + timeout
            while time.monotonic() < end:
                try:
                    chunk = s.recv(4096)
                except socket.timeout:
                    break
                if not chunk:
                    break
                data += chunk
                text = data.replace(b"\0", b"").replace(b"\r", b"").decode(errors="replace")
                if not text.endswith("\n"):
                    continue
                for line in text.splitlines():
                    # Output lines follow the "% " prompt.
                    line = line.removeprefix("% ")
                    if line.startswith(f"{tag}="):
                        return line[len(tag) + 1:]
    except OSError:
        return None
    return None


def wait_for(what: str, test, timeout: float, interval: float = 1.0) -> bool:
    end = time.monotonic() + timeout
    while time.monotonic() < end:
        if test():
            return True
        time.sleep(interval)
    log(f"timed out after {timeout:.0f}s waiting for {what}")
    return False


# --- sandboxes ---------------------------------------------------------------

def build_sandbox(vanilla: Path, vl2s: list[Path], gamedata: Path) -> None:
    if gamedata.exists():
        shutil.rmtree(gamedata)
    for src_dir, dirs, files in os.walk(vanilla):
        rel_dir = Path(src_dir).relative_to(vanilla)
        dst_dir = gamedata / rel_dir
        dst_dir.mkdir(parents=True, exist_ok=True)
        copy_dir = any(str(rel_dir) == d or str(rel_dir).startswith(d + "/") for d in COPIED_DIRS)
        for name in files:
            if (name in SKIPPED_NAMES or name.startswith(SKIPPED_PREFIXES)
                    or name.lower().endswith(SKIPPED_SUFFIXES)):
                continue
            src = Path(src_dir) / name
            dst = dst_dir / name
            if copy_dir or name.lower().endswith(COPIED_SUFFIXES):
                shutil.copy2(src, dst)
            else:
                dst.symlink_to(src)
        dirs[:] = [d for d in dirs if not (rel_dir == Path(".") and d in SKIPPED_NAMES)]
    for vl2 in vl2s:
        (gamedata / "Classic" / vl2.name).symlink_to(vl2.resolve())


def append_prefs(path: Path, lines: list[str]) -> None:
    with path.open("a", newline="") as f:
        f.write("\r\n// harness\r\n" + "".join(line + "\r\n" for line in lines))


def configure(inst: Instance, gamedata: Path, args, opentribes_bin: Path) -> None:
    prefs = gamedata / "Classic" / "prefs"
    if inst.server:
        append_prefs(prefs / "ServerPrefs.cs", [
            f'$Host::Map = "{args.mission}";',
            f'$Host::MissionType = "{args.mission_type}";',
            f"$Host::Port = {inst.game_port};",
            "$Host::Dedicated = 1;",
            "$Host::BotsEnabled = 0;",
            "$Host::ClassicRandomMissions = 0;",
            f'$Host::GameName = "{"Retail" if inst.pair == "retail" else "OpenTribes"} harness";',
        ])
    else:
        append_prefs(prefs / "ClientPrefs.cs", [
            f'$pref::Player0 = "{inst.player}\\tHuman Male\\tswolf\\tMale1";',
            "$pref::Player::Count = 1;",
            '$pref::Player::Current = "0";',
            "$pref::Audio::musicEnabled = 0;",
            "$pref::Video::fullScreen = 0;",
            '$pref::Video::resolution = "800 600 32";',
            '$pref::SkipIntro = "1";',
            "$pref::AcceptedEULA = 1;",
        ])
    if inst.engine == "opentribes":
        shutil.copy2(opentribes_bin, gamedata / "OpenTribes")
        (gamedata / "shaders").symlink_to(SHADERS)


def wineprefix(root: Path, inst: Instance) -> Optional[Path]:
    return root / f"wineprefix-{inst.name}" if inst.own_prefix else None


def ensure_wineprefix(prefix: Path) -> None:
    if (prefix / "system.reg").exists():
        return
    log(f"creating Wine prefix {prefix} (first run only)")
    env = dict(os.environ, WINEPREFIX=str(prefix), WINEDLLOVERRIDES="mscoree,mshtml=")
    subprocess.run(["wineboot", "-i"], env=env, check=True,
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    subprocess.run(["wineserver", "-w"], env=env)


# --- processes ---------------------------------------------------------------

def start(inst: Instance, gamedata: Path, logs: Path, connect: Optional[str],
          prefix: Optional[Path] = None) -> None:
    argv = [sys.executable, str(REPO / "scripts" / "launch.py"), inst.engine,
            "--telnet-port", str(inst.telnet)]
    argv += ["--dedicated"] if inst.server else ["--connect", connect]
    env = dict(os.environ, TRIBES2_DIR=str(gamedata))
    if prefix:
        env["WINEPREFIX"] = str(prefix)
    logfile = logs / f"{inst.name}.log"
    log(f"starting {inst.name} (log {logfile})")
    with logfile.open("wb") as out:
        subprocess.Popen(argv, env=env, stdout=out, stderr=subprocess.STDOUT,
                         stdin=subprocess.DEVNULL, start_new_session=True)


def processes_under(root: Path, names: Optional[set[str]] = None) -> dict[int, str]:
    """PIDs whose working directory is inside the harness root (or the named sandboxes)."""
    found = {}
    root = root.resolve()
    for entry in Path("/proc").iterdir():
        if not entry.name.isdigit():
            continue
        try:
            cwd = Path(os.readlink(entry / "cwd"))
            comm = (entry / "comm").read_text().strip()
        except OSError:
            continue
        if root not in cwd.parents:
            continue
        sandbox = cwd.relative_to(root).parts[0]
        if names is None or sandbox in names:
            found[int(entry.name)] = f"{comm} ({sandbox})"
    return found


def down(root: Path, names: Optional[set[str]] = None) -> None:
    procs = processes_under(root, names)
    for pid, what in procs.items():
        log(f"stopping {pid} {what}")
        try:
            os.kill(pid, signal.SIGTERM)
        except ProcessLookupError:
            pass
    wait_for("processes to exit", lambda: not processes_under(root, names), 10, 0.5)
    for pid in processes_under(root, names):
        try:
            os.kill(pid, signal.SIGKILL)
        except ProcessLookupError:
            pass
    wait_for("killed processes to exit", lambda: not processes_under(root, names), 10, 0.5)


def status(root: Path) -> None:
    procs = processes_under(root)
    for inst in INSTANCES:
        running = [pid for pid, w in procs.items() if w.endswith(f"({inst.name})")]
        telnet = "up" if tcp_listening(inst.telnet) else "down"
        line = f"{inst.name:26} telnet {inst.telnet} {telnet:4}"
        if inst.server:
            line += f"  udp {inst.game_port} {'bound' if udp_bound(inst.game_port) else 'free'}"
            if telnet == "up":
                line += f"  mission={telnet_eval(inst.telnet, '$CurrentMission')}"
                line += f" clients={telnet_eval(inst.telnet, 'ClientGroup.getCount()')}"
        elif telnet == "up":
            line += f"  connected={telnet_eval(inst.telnet, 'isObject(ServerConnection)')}"
        print(line + ("" if running else "  (no process)"))


def up(args) -> None:
    root: Path = args.root
    pairs = ("retail", "opentribes") if args.only is None else (args.only,)
    chosen = [i for i in INSTANCES if i.pair in pairs]

    opentribes_bin = args.bin or REPO / "build" / args.config / "game" / "OpenTribes"
    if "opentribes" in pairs and not opentribes_bin.is_file():
        sys.exit(f"no OpenTribes binary at {opentribes_bin}; build it first")
    for path in (args.vanilla, *args.vl2):
        if not path.exists():
            sys.exit(f"missing {path}")

    def busy_instances():
        return ([i for i in chosen if tcp_listening(i.telnet)]
                + [i for i in chosen if i.server and udp_bound(i.game_port)])
    # A server just stopped by `down` can hold its ports for a few seconds.
    wait_for("ports to free", lambda: not busy_instances(), 15, 0.5)
    if busy := busy_instances():
        sys.exit("ports already in use by: " + ", ".join(sorted({i.name for i in busy}))
                 + " (run `down` or stop the other game)")

    logs = root / "logs"
    logs.mkdir(parents=True, exist_ok=True)
    for inst in chosen:
        gamedata = root / inst.name / "GameData"
        log(f"building sandbox {gamedata}")
        build_sandbox(args.vanilla, args.vl2, gamedata)
        configure(inst, gamedata, args, opentribes_bin)
        if prefix := wineprefix(root, inst):
            ensure_wineprefix(prefix)

    ip = local_ip()
    for inst in (i for i in chosen if i.server):
        start(inst, root / inst.name / "GameData", logs, None)
    for inst in (i for i in chosen if i.server):
        wait_for(f"{inst.name} telnet {inst.telnet}", lambda: tcp_listening(inst.telnet), 120)
        wait_for(f"{inst.name} game port {inst.game_port}", lambda: udp_bound(inst.game_port), 120)
        wait_for(f"{inst.name} to load {args.mission}",
                 lambda: telnet_eval(inst.telnet, "$missionRunning") == "1", 180, 2)
    for inst in (i for i in chosen if not i.server):
        server = BY_NAME[inst.joins]
        start(inst, root / inst.name / "GameData", logs, f"{ip}:{server.game_port}",
              wineprefix(root, inst))
        # Two Wine clients starting at once race for the prefix; space them out.
        wait_for(f"{inst.name} telnet {inst.telnet}", lambda: tcp_listening(inst.telnet), 120)
    for inst in (i for i in chosen if not i.server):
        server = BY_NAME[inst.joins]
        wait_for(f'"{inst.player}" on {server.name}',
                 # The game keeps the first 16 characters of a name.
                 lambda: inst.player[:16] == (telnet_eval(
                     server.telnet,
                     'ClientGroup.getCount() > 0 ? ClientGroup.getObject(0).nameBase : ""') or ""),
                 180, 2)
    status(root)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("action", nargs="?", default="up", choices=["up", "down", "status"])
    parser.add_argument("--only", choices=["retail", "opentribes"], help="start one pair")
    parser.add_argument("--config", default="debug", help="OpenTribes build directory under build/")
    parser.add_argument("--slot", type=int, default=0,
                        help="run beside other copies: ports +10*N, own root and Wine prefixes")
    parser.add_argument("--root", type=Path, help="default ~/.cache/opentribes-harness[-N]")
    parser.add_argument("--bin", type=Path, help="OpenTribes binary (default build/<config>/game/OpenTribes)")
    parser.add_argument("--vanilla", type=Path, default=DEFAULT_VANILLA,
                        help="vanilla GameData without the QoL patch")
    parser.add_argument("--vl2", type=Path, action="append", default=[],
                        help="map pack to add to every sandbox's Classic folder (repeatable)")
    parser.add_argument("--mission", default="Firestorm")
    parser.add_argument("--mission-type", default="CTF")
    args = parser.parse_args()
    if args.root is None:
        args.root = DEFAULT_ROOT if args.slot == 0 else Path(f"{DEFAULT_ROOT}-{args.slot}")
    for inst in INSTANCES:
        inst.telnet += 10 * args.slot
        if inst.game_port:
            inst.game_port += 10 * args.slot
        if args.slot and not inst.server:
            # Slot 0's first client already holds the default prefix.
            inst.own_prefix = True

    names = None if args.only is None else {i.name for i in INSTANCES if i.pair == args.only}
    if args.action == "down":
        down(args.root, names)
    elif args.action == "status":
        status(args.root)
    else:
        down(args.root, names)
        up(args)


if __name__ == "__main__":
    main()
