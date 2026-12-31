# OpenCode Badge for FoloToy AI Passport

A companion application for the FoloToy AI Passport (ESP32-C3, 8 MB Flash, 240x320
ST7789P3 display, three ADC-ladder buttons, optional CW2017 battery gauge). The badge
connects over encrypted Bluetooth LE to a small host bridge that polls a local
OpenCode server, then turns session activity into a pocket-sized status display with
a pixel companion.

This branch replaces the baseline hardware-test demo with the badge application. The
UI is an original dark dashboard with standard Montserrat fonts; no demo test screens
or pixel theme are reused.

## Features

- Smartwatch-style launcher with a large clock, date, link/battery status and
  rounded app tiles in a two-column grid (six tiles per page, page dots).
- App tiles:
  1. **Display** - adjust screen brightness (25/50/75/100%, persisted in NVS)
     and view the auto screen-off timeout.
  2. **SOS** - emergency siren through the ES8311 speaker with a flashing red
     screen; shows the saved profile contact. Press OK to start/stop.
  3. **My Pass** - UMT staff card template (maroon university banner, UMT/STAFF
     mark, photo, navy name plate, designation and email) populated from the
     official AI Passport app profile/avatar sync.
  4. **Settings** - host, OpenCode version, BLE link state, Wi-Fi/OpenCode state,
     firmware version, battery, brightness, screen-off timeout and Solat zone.
  5. **Alerts** - up to three pending permission requests, questions or Uptime
     Kuma alerts with session id. Display only: approvals and answers stay in
     OpenCode on the host.
  6. **Music** - three built-in locally synthesised melodies with play/pause and
     track selection.
  7. **Camera** - AI Passport has no camera sensor; the tile explains this and
     OK opens the Album viewer.
  8. **Remote** - send an immediate OpenCode refresh request or turn the screen
     off.
  9. **Radio** - three locally synthesised ambient stations (Focus Noise, Ocean
     Waves, Gentle Rain) with play/pause and station selection.
  10. **Solat** - daily prayer times for Kuala Terengganu (Fajr 20 / Isha 18)
      with the next prayer and countdown, calculated on the badge from the
      synced clock.
  11. **AI Bot** - shows the latest question and answer from the AI Passport
      Bridge app. The phone holds the OpenCode Go API key and calls
      `deepseek-v4.1-flash`; the badge only receives the text over BLE and
      scrolls long answers with UP / DOWN.
  12. **Album** - full-screen 240x320 photo pushed from the AI Passport app,
      rendered by LVGL's streaming TJPGD decoder; a newly pushed photo switches
      the badge to this screen.
  13. **Companion** - pixel companion canvas that changes mood with OpenCode
      state: offline/sleep, idle, working/focus, and waiting for approval/alert.
  14. **Sessions** - up to three most recently updated sessions with title,
      agent, state, tool, and age.
- Profile and avatar editing from the official FoloToy AI Passport app over the
  TRAECARD BLE service, advertised alongside the OpenCode NUS service so the app
  lists the badge as a Passport. Changes are stored in NVS and survive reboot.
  - `nickname` -> name, `title` -> designation, `intro` -> email/contact line.
    A TRAECARD client may also send an extended `email` key (up to 63 bytes) that
    overrides `intro`.
  - Avatar images are 96x156 8-bit RGB PNGs (the format the app sends). The badge
    centre-crops them to a 96x96 RGB565 picture for the profile badge.
  - Full-Screen Album images are 240x320 baseline JPEGs (the format the app
    sends). The badge streams the JPEG into a dedicated SPIFFS `album` partition
    and displays it full-screen from the file without buffering the frame in RAM.
  - `sleep_min` from the app's Screen-off & Volume setting is applied and
    persisted in NVS (default 15 min; 0 disables automatic screen-off).
- BLE Nordic UART Service with LE Secure Connections passkey pairing. The passkey is
  shown in a full-screen pairing overlay and expires after 90 seconds.
- **Badge Wi-Fi mode**: the badge joins a 2.4 GHz Wi-Fi network and polls the
  OpenCode server directly over the LAN with HTTP Basic auth (username `opencode`).
  No bridge process or computer Bluetooth connection is needed after setup. Wi-Fi
  and OpenCode settings are configured once over the encrypted BLE link with
  `host/configure_badge.py`, stored in NVS, and shown on the Settings screen.
  The poll interval defaults to 2 seconds and is configurable.
- Optional computer bridge (`host/opencode_bridge.py`) for setups without badge
  Wi-Fi: it polls OpenCode and sends the same snapshots over BLE NUS, also read-only
  and never posting approvals or answers.
- Power friendly backlight policy: full brightness on activity, dim after 15 s,
  then screen off after the auto-off minutes set in the AI Passport app
  (`sleep_min`, default 15 min; 0 disables automatic screen-off). Any button or
  a pairing request wakes the screen.

## Controls

| Input | Action |
| --- | --- |
| Launcher `UP` / `DOWN` | Move the focus ring between app tiles (wraps and flips pages) |
| Launcher `OK` | Open the focused tile |
| Launcher `OK` long | Turn the screen off/on |
| Inside an app `OK` long | Return to the launcher (stops Music/Radio/SOS) |
| Inside Display | `UP`/`DOWN` adjust brightness, `OK` cycles brightness |
| Inside SOS | `OK` toggles the siren + screen flash |
| Inside Music / Radio | `OK` plays/pauses, `UP`/`DOWN` changes track/station |
| Inside Remote | `UP`/`DOWN` selects, `OK` runs Refresh OpenCode or Screen off |
| Inside Camera | `OK` opens Album |
| Inside AI Bot | `UP`/`DOWN` scroll answer pages |
| Any key | Wake a dimmed or off screen without changing the current tile/app |

Buttons are polled by the BSP and delivered through a non-blocking queue to a single
application task; LVGL is only touched under `bsp_lvgl_lock()`.

## Protocol summary

### OpenCode host bridge (NUS)

All BLE lines are newline-delimited ASCII JSON and fit in one bounded line buffer
(3072 bytes). Snapshots are capped by the bridge well below that limit.

- Bridge -> badge: `{"type":"snapshot","v":1,"seq":N,"host":"...","oc":"...","time":UNIX,"overall":0..3,"busy":N,"idle":N,"total":N,"tokens":N,"sessions":[...],"prompts":[...]}`
  - `overall`: 0 offline, 1 idle, 2 working, 3 waiting.
  - `sessions[]`: `id`, `title`, `agent`, `model`, `tool`, `tokens`, `updated`, `age`, `state` (0 idle, 1 busy, 2 retry).
  - `prompts[]`: `id`, `session_id`, `title`, `kind` (0 permission, 1 question).
- Badge -> bridge: `hello` on secure link, `ack` for each snapshot sequence, and
  `refresh` when `OK` is clicked.
- Non-ASCII text from OpenCode is reduced to `?` because the badge uses Montserrat
  Latin fonts; control characters are sanitized before rendering.
- Config line (sent by `host/configure_badge.py`):
  `{"type":"config","v":1,"wifi_ssid":"...","wifi_password":"...","opencode_url":"http://LAN-IP:4096","opencode_password":"...","interval":2}`
  plus `clear_wifi`/`clear_opencode`. Credentials are parsed as raw UTF-8 and
  never logged. The badge answers `{"type":"config_ack","v":1,"ok":true}` or
  `{"type":"config_ack","v":1,"ok":false,"error":"..."}`.

### AI Passport app (TRAECARD)

- Service `54524145-4341-5244-0000-000000000000` with COMMAND `...0010` (write),
  NOTIFY `...0011` (notify/indicate) and IDENTITY `...0012` (read). The TRAECARD
  service UUID is advertised in the main advertising packet; the `OpenCode-XXYYZZ`
  name is in the scan response so both apps can discover the badge.
- Frames are `[0x01][type][len lo][len hi][payload <= 256]`, split across GATT
  writes and reassembled by a streaming parser.
  - `type 0x01` CONFIG: one JSON object. `nickname`/`name`, `title`, `intro`/`email`
    are applied when present, persisted and acknowledged with `[0x01][0x01]`
    (DONE). Malformed JSON returns `0x13`; over-long fields return `0x15`;
    unsupported keys are ignored. Device replies use `[type][status]`, where
    `0x00` is ACK, `0x01` DONE and `0x10..0x1D` are errors.
  - `type 0x02` IMAGE: streamed as BEGIN `[0x00][u32 LE length]`, DATA
    `[0x01][<=220 bytes]` and END `[0x02]`. PNG data is decoded incrementally as
    the official 96x156 RGB avatar (no whole-image buffer; 48 KiB protocol cap),
    saved as 96x96 RGB565 to NVS and acknowledged with DONE. JPEG data is
    streamed to the album SPIFFS partition, validated as 240x320 baseline JPEG,
    committed as `/album/fullscreen.jpg` and shown full-screen on the Album
    screen. Streams over 48 KiB return `0x15`; unsupported/corrupt images return
    `0x17`.
  - `type 0x03` SCORE (boot music) and `type 0x07` CONTROL are not supported and
    return `0x18`.
- IDENTITY returns 72 bytes: version 1, provisioned bit 0, 12-hex serial derived
  from the Bluetooth MAC at bytes 2..25 and `OpenCode` hardware text at bytes
  58..65.
- TRAECARD reads and writes are accepted on the single active BLE link without
  requiring a pairing flow, matching the official app's behaviour. The badge does
  not force pairing on connect; the OpenCode NUS link requires the authenticated,
  bonded LE Secure Connections passkey link, initiated from the host OS Bluetooth
  pairing UI (the badge shows the six-digit passkey).

## Badge Wi-Fi setup (recommended)

The badge supports only **2.4 GHz Wi-Fi**. Your OpenCode server must listen on an
address reachable from the LAN (not only `127.0.0.1`) and the computer firewall
must allow the port (default `4096`). For example, verify from another device on
the same network:

```bash
curl -u "opencode:$OPENCODE_SERVER_PASSWORD" http://192.168.1.20:4096/session
```

1. Pair/bond the badge from your computer's Bluetooth settings. It advertises as
   `OpenCode-XXYYZZ`; enter the six-digit passkey shown on the badge.
2. Install `bleak` once: `python3 -m pip install bleak`.
3. Send the Wi-Fi and OpenCode settings from the repository:

```bash
cd /home/hafriz/ai-passport
python3 host/configure_badge.py \
  --wifi-ssid 'HomeWiFi' \
  --wifi-password 'your-wifi-password' \
  --opencode-url 'http://192.168.1.20:4096' \
  --opencode-password "$OPENCODE_SERVER_PASSWORD"
```

`--opencode-password` defaults to `OPENCODE_SERVER_PASSWORD`; if either password
is omitted in a terminal, the script prompts without echoing. Preview the config
without sending (passwords are redacted) with `--dry-run`. Other options:
`--interval SECONDS` (1-3600, default 2), `--clear-wifi`, `--clear-opencode`.

After saving, the badge connects to Wi-Fi automatically and polls OpenCode
directly; the companion and sessions update without running `opencode_bridge.py`
or keeping a computer Bluetooth connection. The Link & Info screen shows the
`WIFI` state (`CONNECTED`, `CONNECTING`, `ERROR`, `NOT SET`). The badge still
accepts one BLE connection at a time for profile sync/setup, while Wi-Fi polling
continues independently.

## Optional computer BLE bridge

If you do not configure badge Wi-Fi, the badge can still be monitored by a
computer running the bridge over BLE. Requirements: Python 3.10+ for the
standard-library-only bridge. BLE sending also needs the optional `bleak` package.

```bash
python3 -m pip install bleak   # only needed for BLE output
export OPENCODE_SERVER_PASSWORD='your-opencode-server-password'
export OPENCODE_URL='http://127.0.0.1:4096'   # optional, default shown

# Preview a snapshot without BLE:
python3 host/opencode_bridge.py --dry-run --once

# Send one snapshot to the first OpenCode-* BLE device:
python3 host/opencode_bridge.py --once

# Poll and send until interrupted; reacts immediately to badge refresh requests:
python3 host/opencode_bridge.py --interval 2
```

Useful options: `--host NAME`, `--password PASSWORD`, `--device-prefix OpenCode-`,
`--scan-timeout 8`. Pair the badge from the host operating system's Bluetooth UI
when prompted; compare the six-digit passkey shown on the badge, then rerun the
bridge. The bridge scans for a device name beginning with `OpenCode-` and writes
chunks sized from the negotiated BLE MTU (capped at 244 bytes) to the NUS RX
characteristic.

OpenCode API access verified for this bridge:

- `GET /session`
- `GET /session/status`
- `GET /permission`
- `GET /question`
- `GET /session/{id}/message` (best-effort agent/model/tool/token extraction)

Snapshots are marked offline by the badge if the link is not secure or no snapshot
has arrived for 10 seconds.

## Build and tests

The project targets ESP-IDF 5.5.3 for ESP32-C3. Activate the ESP-IDF environment,
then:

```bash
./tools/validate.sh --static    # repository checks + host C/Python tests
./tools/validate.sh --firmware  # clean ESP-IDF build + merged image verification
./tools/validate.sh             # complete gate
```

The merged flash image is produced at `build/FoloToy-AI-Passport-full.bin` along with
the archived verified bundle under `build/firmware/<sha256>/`. Flashing is a separate,
explicitly authorized step; the build itself does not program a device.

Host tests cover OpenCode snapshot protocol parsing/formatting, state/power/navigation
logic, Wi-Fi/OpenCode state gating, pixel sprite surface layout, TRAECARD frame
reassembly, config JSON limits, image streaming and identity encoding, PNG avatar
decoding/unfiltering/CRC checks, JPEG album header validation, profile state updates, badge-direct OpenCode JSON
mapping/HTTP-date/auth parsing, the BLE configuration script, and bridge snapshot
mapping/auth/chunking with a local mock OpenCode server.

## Hardware notes

- ESP32-C3 with 8 MB Flash and no PSRAM. The partition table keeps NVS (enlarged
  to 0x37000 bytes for profile strings, avatar blob and BLE bonds), PHY data, an
  `album` SPIFFS partition (0x41000..0x80000) for the full-screen JPEG, and one
  factory application starting at 0x80000.
- Display: ST7789P3 240x320 over SPI, backlight on GPIO21 via LEDC.
- Buttons: three keys on a shared ADC pin, handled by the BSP button service.
- Optional battery gauge: CW2017 on the shared I2C bus; missing hardware degrades to
  a hidden indicator instead of blocking startup.
- BLE device name: `OpenCode-XXYYZZ` derived from the Bluetooth MAC address.
- NimBLE is configured for a single encrypted peripheral connection with LE Secure
  Connections, bonding persistence in NVS, and passkey entry. Pair from the host's
  Bluetooth settings to use the OpenCode NUS link; the badge shows the six-digit
  code. The TRAECARD profile service remains usable without pairing, and the Wi-Fi
  driver is initialized only after Wi-Fi credentials are configured to preserve RAM.

## Known limits

- Snapshot data is display-only; the badge cannot approve permissions or answer
  questions.
- Message-level metadata is best-effort because OpenCode message payload shapes vary
  between versions; sessions still appear from `/session` when message parsing is
  unavailable.
- TRAECARD support covers profile text, the avatar picture, the full-screen
  album JPEG and the `sleep_min` auto screen-off setting. Album images must be
  240x320 8-bit baseline JPEGs as sent by the official app. Boot music, device
  control/installer mode, volume and other sleep settings are acknowledged/ignored
  or rejected as described above. Built-in TRAE avatar names
  are not available on this badge.
- The official app's `intro` field is limited to 15 characters, so a full email
  address fits only through the extended `email` config key; `intro` text is shown
  in the email/contact line as sent.
- Profile text is sanitized to printable ASCII because the UI uses built-in
  Montserrat fonts; non-ASCII characters are shown as `?`.
- Badge Wi-Fi uses plain HTTP on the local network only; HTTPS, remote Internet
  servers and captive-portal/BLUFI Wi-Fi provisioning are not implemented. Wi-Fi and
  OpenCode credentials are stored in NVS without flash encryption.
- Direct OpenCode polling fetches `/session`, `/session/{id}/message` for the three
  newest sessions, `/session/status`, `/permission` and `/question`; each HTTP body
  is capped at 32 KiB and requests time out after 4 seconds. Wi-Fi stays associated
  while the badge is powered, which reduces battery life compared with BLE-only
  operation.
- On-device rendering, BLE pairing, profile sync from the phone app, Wi-Fi
  association/HTTP polling against a live OpenCode server, button feel, and battery
  readings require hardware validation and are not proven by host tests or a
  successful build.
