#!/usr/bin/env -S uv run
# /// script
# requires-python = ">=3.8"
# dependencies = [
#   "pyserial>=3.5",
# ]
# ///
"""
Claude Code usage dashboard updater.

Reads 5h and 7d utilization from Anthropic rate-limit headers (same technique
as clawdmeter) and sends two percentages to the Arduino via serial every 5 min.

Usage:
    uv run update_display.py [/dev/ttyACM0]
    # or directly if executable:
    ./update_display.py [/dev/ttyACM0]

If no port is given, the script auto-detects the first USB serial device.
uv handles the pyserial dependency automatically.
"""

import json
import os
import re
import signal
import sys
import time
import urllib.request
import urllib.error
from datetime import datetime, timezone

import serial
import serial.tools.list_ports

CREDENTIALS_PATH = os.path.expanduser("~/.claude/.credentials.json")
API_URL = "https://api.anthropic.com/v1/messages"
UPDATE_INTERVAL  = 300  # seconds (5 minutes)
BAUD_RATE        = 115200
DEVICE_HELLO     = "CLAUDE_DASHBOARD_READY"
HELLO_TIMEOUT    = 12  # seconds to wait for hello after opening port


def read_access_token():
    with open(CREDENTIALS_PATH, "r") as f:
        data = json.load(f)

    if isinstance(data, dict):
        if "accessToken" in data:
            return data["accessToken"]
        if "claudeAiOauth" in data and "accessToken" in data["claudeAiOauth"]:
            return data["claudeAiOauth"]["accessToken"]

    # Fallback: regex scan for any accessToken value
    text = json.dumps(data)
    m = re.search(r'"accessToken"\s*:\s*"([A-Za-z0-9_\-.~+/=]{20,})"', text)
    if m:
        return m.group(1)

    raise ValueError("Could not extract accessToken from " + CREDENTIALS_PATH)


def parse_reset_header(value):
    """Parse a reset header (Unix timestamp or ISO 8601) into a UTC datetime, or None."""
    if not value:
        return None
    try:
        return datetime.fromtimestamp(int(value), tz=timezone.utc)
    except (ValueError, TypeError):
        pass
    try:
        return datetime.fromisoformat(value.replace("Z", "+00:00"))
    except (ValueError, AttributeError):
        return None


def get_usage():
    """Return (session_pct, weekly_pct, session_reset_h, session_reset_m,
               weekly_reset_day, weekly_reset_time)."""
    token = read_access_token()

    payload = json.dumps({
        "model": "claude-haiku-4-5-20251001",
        "max_tokens": 1,
        "messages": [{"role": "user", "content": "hi"}],
    }).encode()

    req = urllib.request.Request(
        API_URL,
        data=payload,
        headers={
            "Content-Type": "application/json",
            "Authorization": f"Bearer {token}",
            "anthropic-version": "2023-06-01",
            "anthropic-beta": "oauth-2025-04-20",
        },
    )

    with urllib.request.urlopen(req, timeout=30) as resp:
        hdrs = {k.lower(): v for k, v in resp.headers.items()}

    def pct(key):
        val = hdrs.get(key, "0")
        try:
            return max(0, min(100, int(round(float(val) * 100))))
        except (ValueError, TypeError):
            return 0

    session_pct = pct("anthropic-ratelimit-unified-5h-utilization")
    weekly_pct  = pct("anthropic-ratelimit-unified-7d-utilization")

    now = datetime.now(timezone.utc)

    # Session reset countdown (hours + minutes)
    session_reset_h, session_reset_m = 0, 0
    session_reset_dt = parse_reset_header(hdrs.get("anthropic-ratelimit-unified-reset"))
    if session_reset_dt:
        secs = max(0, int((session_reset_dt - now).total_seconds()))
        session_reset_h = secs // 3600
        session_reset_m = (secs % 3600) // 60

    # Weekly reset day + local time
    weekly_reset_day  = "???"
    weekly_reset_time = "--:--"
    weekly_reset_dt = parse_reset_header(hdrs.get("anthropic-ratelimit-unified-7d-reset"))
    if weekly_reset_dt:
        local_dt = weekly_reset_dt.astimezone()
        weekly_reset_day  = local_dt.strftime("%a")   # Mon, Tue, …
        weekly_reset_time = local_dt.strftime("%H:%M")

    return (session_pct, weekly_pct,
            session_reset_h, session_reset_m,
            weekly_reset_day, weekly_reset_time)


def find_serial_port():
    for port in serial.tools.list_ports.comports():
        desc = (port.description or "").lower()
        if any(kw in desc for kw in ["arduino", "pico", "usb serial", "ch340", "cp210", "acm"]):
            return port.device

    for candidate in ["/dev/ttyACM0", "/dev/ttyACM1", "/dev/ttyUSB0", "/dev/ttyUSB1"]:
        if os.path.exists(candidate):
            return candidate

    return None


def idle_wait(ser, interval):
    """Wait up to interval seconds, but return True early if device sends HELLO."""
    deadline = time.time() + interval
    while time.time() < deadline:
        line = ser.readline().decode(errors="replace").strip()
        if line == DEVICE_HELLO:
            return True  # device reconnected mid-sleep
    return False


def open_device(port):
    """Open port and wait for CLAUDE_DASHBOARD_READY to confirm it's our device."""
    ser = serial.Serial(port, BAUD_RATE, timeout=1)
    time.sleep(2)  # let the board finish any DTR-triggered reset
    deadline = time.time() + HELLO_TIMEOUT
    while time.time() < deadline:
        try:
            line = ser.readline().decode(errors="replace").strip()
        except serial.SerialException:
            ser.close()
            raise
        if line == DEVICE_HELLO:
            return ser
    ser.close()
    raise serial.SerialException(f"{port}: device did not send {DEVICE_HELLO!r}")


def connect_loop(fixed_port=None):
    """Keep scanning until we find and handshake with the device."""
    while True:
        port = fixed_port or find_serial_port()
        if port:
            try:
                print(f"Trying {port}...")
                ser = open_device(port)
                print(f"Connected to {port}")
                return ser, port
            except (serial.SerialException, OSError) as exc:
                print(f"  {exc}", file=sys.stderr)
        else:
            print("No serial port found.", file=sys.stderr)
        time.sleep(5)


def main():
    fixed_port = sys.argv[1] if len(sys.argv) > 1 else None
    ser = None
    port = None

    def on_shutdown(sig, frame):
        try:
            if ser:
                ser.write(b"SHUTDOWN\n")
                ser.flush()
        except Exception:
            pass
        sys.exit(0)

    signal.signal(signal.SIGTERM, on_shutdown)
    signal.signal(signal.SIGINT, on_shutdown)

    while True:
        if ser is None:
            ser, port = connect_loop(fixed_port)

        try:
            session_pct, weekly_pct, srh, srm, wrd, wrt = get_usage()
            ts = datetime.now().strftime("%H:%M")
            msg = f"{session_pct} {weekly_pct} {ts} {srh} {srm} {wrd} {wrt}\n"
            ser.write(msg.encode())
            ser.flush()
            print(f"[{ts}] 5h={session_pct}%  7d={weekly_pct}%  "
                  f"session_reset={srh}h{srm:02d}m  weekly_reset={wrd} {wrt}  -> sent to {port}")
        except serial.SerialException as exc:
            print(f"[{datetime.now().strftime('%H:%M')}] Serial error: {exc} — reconnecting...",
                  file=sys.stderr)
            try:
                ser.close()
            except Exception:
                pass
            ser = None
            port = None
            continue  # skip sleep, reconnect immediately
        except Exception as exc:
            print(f"[{datetime.now().strftime('%H:%M')}] Error: {exc}", file=sys.stderr)

        try:
            if idle_wait(ser, UPDATE_INTERVAL):
                print(f"[{datetime.now().strftime('%H:%M')}] Device reconnected — sending immediate update")
                continue  # skip sleep, send right away
        except serial.SerialException as exc:
            print(f"[{datetime.now().strftime('%H:%M')}] Serial error: {exc} — reconnecting...",
                  file=sys.stderr)
            try:
                ser.close()
            except Exception:
                pass
            ser = None
            port = None


if __name__ == "__main__":
    main()
