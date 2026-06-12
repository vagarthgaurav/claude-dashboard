# Claude Dashboard

A physical desk widget that shows your Claude Code quota usage on a We Act Studio 2.13" e-paper display, updated every minute via USB serial.


## Hardware

| Part | Detail |
|------|--------|
| Display | We Act Studio 2.13" black/white e-paper, 122×250px |
| Board | RP2040-based (Raspberry Pi Pico or compatible) |
| Connection | USB serial at 115200 baud |

**Pin wiring:**

| Signal | Pin |
|--------|-----|
| BUSY | 8 |
| RST | 7 |
| DC | 6 |
| CS | 5 |
| SCK | 2 |
| MOSI | 4 |

## How it works

1. `scripts/update_display.py` runs on the host machine (Linux)
2. Every minute it reads `~/.claude/.credentials.json` for your Claude OAuth token
3. Makes a minimal API call to Anthropic (Haiku, 1 token) — same technique as [clawdmeter](https://github.com/josephschmitt/clawdmeter)
4. Reads two response headers:
   - `anthropic-ratelimit-unified-5h-utilization` → session usage %
   - `anthropic-ratelimit-unified-7d-utilization` → weekly usage %
5. Sends a line over serial: `<session_pct> <weekly_pct> <HH:MM> <reset_h> <reset_m> <reset_day> <reset_time>`
6. Arduino parses the line and redraws the e-paper display

## Serial protocol

```
<session_pct> <weekly_pct> <HH:MM> <srh> <srm> <wrd> <wrt>\n
```

Example:

```
45 23 14:23 2 34 Mon 09:00
```

Special command sent on host shutdown:

```
SHUTDOWN\n
```

The Arduino responds to `SHUTDOWN` by showing the Claude logo full-screen (e-paper holds the image with no power).

## Files

```
claude_dashboard.ino        — Arduino sketch
claude_logo.h               — Logo bitmaps (full + small)
claude-dashboard.service    — systemd user service template (paths filled in by install.sh)
install.sh                  — Installs script and service, enables systemd unit
scripts/
  update_display.py         — Host-side Python daemon (uv, PEP 723)
```

## Arduino setup

1. Install libraries via Arduino Library Manager:
   - `GxEPD2` by ZinggJM
   - `U8g2_for_Adafruit_GFX` by olikraus
2. Open `claude_dashboard.ino` and upload to your board

## Host setup

### Requirements

- [uv](https://docs.astral.sh/uv/) — handles the `pyserial` dependency automatically
- User must be in the `dialout` group for serial port access:

```bash
sudo usermod -aG dialout $USER
# log out and back in for this to take effect
```

### Run manually

```bash
uv run scripts/update_display.py          # auto-detects serial port
uv run scripts/update_display.py /dev/ttyACM0  # explicit port
```

### Run as a systemd user service

Run the install script — it copies the Python script to a directory of your choice (default `~/.local/share/claude-dashboard/`), writes the service file with the correct paths to `~/.config/systemd/user/`, and enables the service:

```bash
bash install.sh                        # prompts for directory, Enter = default
bash install.sh ~/my/custom/path       # pass directory as argument to skip prompt
loginctl enable-linger $USER           # keep running when logged out
```

If `uv` is not at `~/.local/bin/uv`, point the script at it:

```bash
UV_BIN=/usr/bin/uv bash install.sh
```

Check status and logs:

```bash
systemctl --user status claude-dashboard
journalctl --user -u claude-dashboard -f
```

### Shutdown behaviour

When the host shuts down, systemd sends `SIGTERM` to the daemon. The signal handler sends `SHUTDOWN\n` over serial before exiting, causing the Arduino to display the Claude logo full-screen. The e-paper image persists indefinitely with no power.

The service has `TimeoutStopSec=10` to give the serial write time to complete before the kernel force-kills the process.

## Port auto-detection

The script scans USB serial port descriptions for keywords: `arduino`, `pico`, `usb serial`, `ch340`, `cp210`, `acm`. If none match, it falls back to `/dev/ttyACM0`, `/dev/ttyACM1`, `/dev/ttyUSB0`, `/dev/ttyUSB1` in order.
