#!/usr/bin/env python3
import argparse
import os
import shlex
import socket
import sys
from pathlib import Path
from typing import Literal, Optional

GAMEDATA = Path(
    os.environ.get("TRIBES2_DIR")
    or Path.home() / ".wine/drive_c/Dynamix/Tribes2/GameData"
)

TELNET_RW = "rw"
TELNET_RO = "ro"
GAME_PORT = 28000


def local_ip() -> str:
    if address := os.environ.get("TRIBES2_LOCAL_IP"):
        return address
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
        s.connect(("1.1.1.1", 80))
        return s.getsockname()[0]


def port_in_use(port: int) -> bool:
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as s:
        s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        try:
            s.bind(("", port))
        except OSError:
            return True
        return False


def delete_dso_files() -> None:
    for root, _, files in os.walk(GAMEDATA):
        for name in files:
            if name.lower().endswith(".dso"):
                path = Path(root) / name
                print("- rm", path, file=sys.stderr, flush=True)
                path.unlink()


def exec(*args) -> None:
    print("+", shlex.join(args), file=sys.stderr, flush=True)
    os.chdir(GAMEDATA)
    os.execv(args[0], args)


def launch(
    mode: Literal["retail", "opentribes"],
    telnet_port: Optional[int] = None,
    connect_to: Optional[str] = None,
    dedicated: bool = False,
    online: bool = False,
) -> None:
    if dedicated and connect_to:
        raise ValueError("a dedicated server can't connect to another server")

    if mode == "opentribes":
        argv = ["./OpenTribes"]
    else:
        argv = ["/usr/bin/wine", "Tribes2.exe"]

    argv += ["-online" if online else "-nologin"]

    if dedicated:
        argv += ["-dedicated"]

    if connect_to:
        if ":" not in connect_to:
            connect_to = f"{connect_to}:{GAME_PORT}"
        argv += ["-connect", f"IP:{connect_to}"]

    if telnet_port:
        if port_in_use(telnet_port):
            sys.exit(f"telnet port {telnet_port} is already in use")
        argv += [
            "-telnetParams", str(telnet_port), TELNET_RW, TELNET_RO
        ]

    argv += [
        "-mod", "Classic"
    ]

    delete_dso_files()
    exec(*argv)


def restart_clients():
    subprocess.run("pkill -9 -x Tribes2.exe", shell=True)
    subprocess.run("pkill -9 -x OpenTribes", shell=True)
    time.sleep(4)
    for cmd in ('just retail 2327', 'just opentribes release 2326'):
        subprocess.Popen(f'cd {REPO} && {cmd} > {LOG}/{cmd.split()[1]}.log 2>&1',
                         shell=True, start_new_session=True)
        time.sleep(2)
    for _ in range(100):
        out = subprocess.run("ss -ltn", shell=True, capture_output=True, text=True).stdout
        if ":2326" in out and ":2327" in out:
            break
        time.sleep(3)
    time.sleep(10)


def main() -> None:
    parser = argparse.ArgumentParser(description="Launch Tribes 2 from the GameData directory.")
    parser.add_argument("mode", choices=["opentribes", "retail"])
    parser.add_argument("--dedicated", action="store_true")
    parser.add_argument("--telnet-port", type=int)
    parser.add_argument(
        "--online", action="store_true",
        help="pass -online to the executable instead of -nologin",
    )
    parser.add_argument(
        "--connect", nargs="?", const="local", metavar="HOST[:PORT]",
        help=f"join a server on start; with no address, the dedicated server on this machine "
             f"at $TRIBES2_LOCAL_IP, or the address that routes to the internet (port {GAME_PORT} by default)",
    )
    args = parser.parse_args()

    if args.dedicated and args.connect:
        parser.error("a dedicated server can't --connect")

    connect_to = local_ip() if args.connect == "local" else args.connect
    launch(args.mode, args.telnet_port, connect_to, args.dedicated, args.online)


if __name__ == "__main__":
    main()
