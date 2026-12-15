"""Run the sign's console commands from the laptop, over Bluetooth.

    python -m officesign.cmd status
    python -m officesign.cmd brightness 8
    python -m officesign.cmd meeting 30 Bob --fun
    python -m officesign.cmd send "w s 34 40 28"

Each command is the same as typing it on the sign's USB serial port (`?` there
lists them), and prints what the sign printed back. The sign takes one
Bluetooth connection, so if the OfficeSign app is running (it holds that
connection) this goes through the app; otherwise it connects to the sign
itself for the one command.

With --host (e.g. --host officesign.local, or its IP address) it goes over
WiFi instead, to TCP port 4244, when the sign is on a network (S shows it).
"""

import argparse
import asyncio
import json
import socket
import sys
import urllib.error
import urllib.request
from datetime import datetime

APP_URL = "http://127.0.0.1:8420/api/command"
TCP_PORT = 4244
PROMPT = b"officesign> "

# The sign's letter for each kind of weather (w on its console).
WEATHER_LETTERS = {"sunny": "s", "cloudy": "c", "partly": "p", "rain": "r", "snow": "n"}


def build_line(args: argparse.Namespace) -> str:
    """The console command line for the parsed arguments."""
    c = args.command
    if c == "status":
        return "S"
    if c == "log":
        return "L"
    if c == "help":
        return "?"
    if c == "brightness":
        return "b" if args.level is None else f"b {args.level}"
    if c == "clock":
        return "c 0" if args.no_weather else "c"
    if c == "vibe":
        return "v"
    if c == "dark":
        return "d"
    if c == "screensaver":
        return "g " + {"drips": "d", "snake": "s", "tetris": "t", "dali": "m", "sand": "p", "hourglass": "h"}[args.which]
    if c == "meeting":
        return f"{'f' if args.fun else 'm'} {args.minutes} {' '.join(args.name)}"
    if c == "weather":
        return f"w {WEATHER_LETTERS[args.condition]} {args.now} {args.high} {args.low}"
    if c == "time":
        # The sign keeps local wall-clock time (and saves it in its DS3231).
        return "t " + datetime.now().strftime("%Y-%m-%d %H:%M:%S")
    if c == "reboot":
        return "r"
    if c == "send":
        return " ".join(args.line)
    raise SystemExit(f"unknown command {c}")


def via_app(line: str) -> str | None:
    """Runs the command through the running app. None if the app isn't
    running."""
    req = urllib.request.Request(
        APP_URL,
        data=json.dumps({"line": line}).encode(),
        headers={"Content-Type": "application/json"},
    )
    try:
        with urllib.request.urlopen(req, timeout=20) as resp:
            return json.load(resp)["output"]
    except urllib.error.HTTPError as exc:
        try:
            detail = json.load(exc)["detail"]
        except Exception:
            detail = str(exc)
        raise SystemExit(f"The app couldn't run it: {detail}")
    except (urllib.error.URLError, ConnectionError):
        return None


def via_wifi(host: str, line: str, timeout: float = 15.0) -> str:
    """Runs the command over the sign's TCP console: wait for the prompt,
    send the line, read until the prompt comes back."""

    def read_to_prompt(sock: socket.socket) -> bytes:
        data = b""
        while not data.endswith(PROMPT):
            chunk = sock.recv(4096)
            if not chunk:
                raise SystemExit(f"{host} hung up" + (f": {data.decode(errors='replace')}" if data else ""))
            data += chunk
        return data[: -len(PROMPT)]

    try:
        with socket.create_connection((host, TCP_PORT), timeout=timeout) as sock:
            read_to_prompt(sock)  # The greeting prompt.
            sock.sendall(line.encode("utf-8") + b"\n")
            if line.strip() == "r":
                # It reboots right after saying so; take what comes.
                try:
                    return read_to_prompt(sock).decode("utf-8", errors="replace")
                except (SystemExit, OSError):
                    return "Rebooting\n"
            return read_to_prompt(sock).decode("utf-8", errors="replace")
    except OSError as exc:
        raise SystemExit(f"Couldn't reach the sign at {host}:{TCP_PORT} over WiFi: {exc}")


async def via_bluetooth(line: str) -> str:
    """Connects to the sign directly, runs the command, and disconnects."""
    from .ble.client import SignClient

    sign = SignClient()
    await sign.connect()
    try:
        return await sign.command(line)
    finally:
        await sign.disconnect()


def main() -> None:
    p = argparse.ArgumentParser(prog="python -m officesign.cmd", description=__doc__.split("\n")[0])
    p.add_argument("--host", help="go over WiFi to this host (e.g. officesign.local) instead of Bluetooth")
    sub = p.add_subparsers(dest="command", required=True)
    sub.add_parser("status", help="mode, time, Bluetooth, health, build (S)")
    sub.add_parser("log", help="the sign's log, from before its last reboot too (L)")
    sub.add_parser("help", help="the sign's own command list (?)")
    b = sub.add_parser("brightness", help="show or set the brightness, 1-255 (b)")
    b.add_argument("level", nargs="?", type=int)
    c = sub.add_parser("clock", help="clock mode (c)")
    c.add_argument("--no-weather", action="store_true")
    sub.add_parser("vibe", help="vibe mode (v)")
    sub.add_parser("dark", help="go dark (d)")
    g = sub.add_parser("screensaver", help="drips, snake (plays itself), sideways tetris, the melting Dali clock, the sand clock or the slow hourglass (g)")
    g.add_argument("which", choices=["drips", "snake", "tetris", "dali", "sand", "hourglass"])
    m = sub.add_parser("meeting", help="meeting mode (m, or f with --fun)")
    m.add_argument("minutes", type=int)
    m.add_argument("name", nargs="+")
    m.add_argument("--fun", action="store_true")
    w = sub.add_parser("weather", help="set the weather (w)")
    w.add_argument("condition", choices=list(WEATHER_LETTERS))
    w.add_argument("now", type=int)
    w.add_argument("high", type=int)
    w.add_argument("low", type=int)
    sub.add_parser("time", help="set the sign's clock from this laptop's (t)")
    sub.add_parser("reboot", help="reboot the sign; it comes back in the same mode (r)")
    s = sub.add_parser("send", help="send any console line, e.g. send b 8")
    s.add_argument("line", nargs="+")
    args = p.parse_args()

    line = build_line(args)
    if args.host:
        sys.stdout.write(via_wifi(args.host, line))
        return
    output = via_app(line)
    if output is None:
        print("(the OfficeSign app isn't running; connecting to the sign directly)",
              file=sys.stderr)
        output = asyncio.run(via_bluetooth(line))
    sys.stdout.write(output)


if __name__ == "__main__":
    main()
