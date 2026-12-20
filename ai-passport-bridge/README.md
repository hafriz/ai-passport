[简体中文](README.zh_CN.md) · **English**

# AI Passport Bridge (Android)

Minimal Android app for the FoloToy AI Passport OpenCode badge.

## What it does
- **Save config to badge**: sends Wi-Fi/OpenCode config over BLE NUS as `{"type":"config","v":1,...}` (same as `../host/configure_badge.py`), then shows `config_ack`.
- **Live bridge**: polls OpenCode (`/session`, `/session/status`, `/permission`, `/question`, `/session/:id/message`) with HTTP Basic auth (`opencode` + password) and writes snapshot JSON to NUS RX (same as `../host/opencode_bridge.py`). Read-only; never approves/answers.

## Use
1. Pair badge in Android Bluetooth settings (`OpenCode-XXYYZZ`, enter 6-digit passkey shown on badge).
2. Install the APK from the GitHub release, or open `ai-passport-bridge/` in Android Studio and run on phone (Android 8+).
3. Fill Wi-Fi (2.4 GHz) / OpenCode URL (`http://<LAN-IP>:4096`, reachable from phone) / password / interval, tap **Save config to badge**.
4. Optional: tap **Start bridge** to push live OpenCode status from phone over BLE (keep app running). Not needed if badge Wi-Fi config works.

## Build
Create/signing uses `keystore/keystore.properties` (not committed) and the local keystore; see `keystore/README.md`. Build with `./gradlew :app:assembleRelease`. Keep the same keystore and `applicationId` for every upgrade so Android installs over the existing app without uninstalling.

## Notes
- OpenCode server must listen on LAN (not only `127.0.0.1`) and firewall must allow port 4096.
- Settings/password stored locally on phone (SharedPreferences) for convenience.
- Name/picture are set by the official FoloToy AI Passport app (TRAECARD), not this bridge.
