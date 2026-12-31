[简体中文](README.zh_CN.md) · **English**

# AI Passport Bridge (Android)

Minimal Android app for the FoloToy AI Passport OpenCode badge.

## What it does
- **Save config to badge**: sends Wi-Fi/OpenCode config over BLE NUS as `{"type":"config","v":1,...}` (same as `../host/configure_badge.py`), then shows `config_ack`.
- **Live bridge**: polls OpenCode (`/session`, `/session/status`, `/permission`, `/question`, `/session/:id/message`) with HTTP Basic auth (`opencode` + password) and writes snapshot JSON to NUS RX (same as `../host/opencode_bridge.py`). Read-only; never approves/answers.
- **Background service**: the bridge runs in a foreground service with a persistent status notification, a partial wake lock, automatic BLE reconnect, and restart after reboot/update. It keeps running when you leave the app or swipe it away.
- **Uptime Kuma monitor**: polls a specific monitor on a published Uptime Kuma status page (default `https://uptime.epembelajaran.umt.edu.my`, slug `elearning`, monitor `Application e-Learning`), sends an Android notification when it goes DOWN/recovers, and adds a badge `UPTIME` alert while it is down. The optional API token is stored only in phone SharedPreferences.

## Use
1. Pair badge in Android Bluetooth settings (`OpenCode-XXYYZZ`, enter 6-digit passkey shown on badge).
2. Install the APK from the GitHub release, or open `ai-passport-bridge/` in Android Studio and run on phone (Android 8+).
3. Fill Wi-Fi (2.4 GHz) / OpenCode URL (`http://<LAN-IP>:4096`, reachable from phone) / password / interval, tap **Save config to badge**.
4. Configure the Uptime Kuma monitor fields (URL, status page slug, monitor name or ID, optional token, poll interval) and tap **Save config to badge** or **Start bridge** to store them.
5. Optional: tap **Start bridge** to push live OpenCode status from phone over BLE and run the Uptime Kuma checks. Allow notifications so the running notification is visible, and tap **Allow background (battery optimization)** if your phone aggressively kills background apps. The bridge keeps running after you leave the app; stop it from the button or the notification's **Stop** action. Not needed if badge Wi-Fi config works.

## Build
Create/signing uses `keystore/keystore.properties` (not committed) and the local keystore; see `keystore/README.md`. GitHub Actions builds the signed APK from repository secrets; see [`docs/development/ci/CI-android-bridge.md`](../docs/development/ci/CI-android-bridge.md). Build with `./gradlew :app:assembleRelease`. Keep the same keystore and `applicationId` for every upgrade so Android installs over the existing app without uninstalling.

## Notes
- OpenCode server must listen on LAN (not only `127.0.0.1`) and firewall must allow port 4096.
- Settings/password stored locally on phone (SharedPreferences) for convenience.
- Name/picture, the full-screen album JPEG and the badge auto screen-off time (`sleep_min`) are set by the official FoloToy AI Passport app (TRAECARD), not this bridge. The badge follows that Screen-off & Volume setting and displays pushed 240x320 baseline JPEG album photos full-screen.


## AI Bot (OpenCode Go + DeepSeek)

The app includes an **AI Bot** section. Paste an OpenCode Go personal API key
(`oc_sk_...`, stored only on the phone), keep the model as
`deepseek-v4.1-flash`, then type a question (auto-sends after a short pause or Enter) or use
**Voice ask** (auto-sends after speech). The phone
calls `https://opencode.ai/inference/go/openai/v1/chat/completions`, sends the
question/answer to the badge over BLE NUS, and the badge opens the **AI Bot**
tile with the answer. The firmware never stores the API key or opens TLS.
