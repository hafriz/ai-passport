[English](README.md) · **简体中文**

# AI Passport Bridge（Android）

FoloToy AI Passport OpenCode 徽章的极简 Android 应用。

## 功能
- **保存配置到徽章**：通过 BLE NUS 发送 Wi-Fi 和 OpenCode 配置 `{"type":"config","v":1,...}`（与 `../host/configure_badge.py` 相同），并显示 `config_ack`。
- **实时桥接**：使用 HTTP Basic 认证（`opencode` 和密码）轮询 OpenCode（`/session`、`/session/status`、`/permission`、`/question`、`/session/:id/message`），将快照 JSON 写入 NUS RX（与 `../host/opencode_bridge.py` 相同）。只读，不会批准权限或回答问题。
- **后台服务**：桥接在带常驻状态通知的前台服务中运行，持有 partial wake lock，自动重连 BLE，并在重启/更新后恢复。离开应用或从最近任务划掉后仍会继续运行。
- **Uptime Kuma 监控**：轮询已发布 Uptime Kuma 状态页中的指定监控项（默认 `https://uptime.epembelajaran.umt.edu.my`、slug `elearning`、监控项 `Application e-Learning`），在 DOWN/恢复时发送 Android 通知，并在宕机期间向徽章添加 `UPTIME` 告警。可选 API token 仅保存在手机 SharedPreferences 中。

## 使用
1. 在 Android 蓝牙设置中配对徽章（`OpenCode-XXYYZZ`，输入徽章上显示的 6 位配对码）。
2. 从 GitHub release 安装 APK，或在 Android Studio 中打开 `ai-passport-bridge/` 并在手机（Android 8+）上运行。
3. 填写 Wi-Fi（2.4 GHz）、OpenCode URL（`http://<LAN-IP>:4096`，手机可访问）、密码和间隔，点击 **Save config to badge**。
4. 填写 Uptime Kuma 监控字段（URL、状态页 slug、监控项名称或 ID、可选 token、轮询间隔），点击 **Save config to badge** 或 **Start bridge** 保存。
5. 可选：点击 **Start bridge** 通过 BLE 从手机推送实时 OpenCode 状态并运行 Uptime Kuma 检查。请允许通知权限，以便显示运行通知；如果手机仍会清理后台应用，请点击 **Allow background (battery optimization)**。离开应用后桥接会继续运行；可点击按钮或通知里的 **Stop** 停止。如果徽章 Wi-Fi 配置可用则不需要。

## 构建
签名使用 `keystore/keystore.properties`（不提交）和本地 keystore；参见 `keystore/README.zh_CN.md`。GitHub Actions 使用仓库 secrets 构建已签名的 APK；参见 [`docs/development/ci/CI-android-bridge.zh_CN.md`](../docs/development/ci/CI-android-bridge.zh_CN.md)。使用 `./gradlew :app:assembleRelease` 构建。每次升级都使用相同的 keystore 和 `applicationId`，这样 Android 可以直接覆盖安装而无需卸载。

## 说明
- OpenCode 服务器必须监听局域网地址（不能仅 `127.0.0.1`），并且防火墙需允许 4096 端口。
- 为方便使用，设置和密码保存在手机本地 SharedPreferences 中。
- 名称、头像、全屏相册 JPEG 以及徽章自动息屏时间（`sleep_min`）由官方 FoloToy AI Passport 应用（TRAECARD）设置，不由本桥接应用设置；徽章会遵循该应用中的“息屏与音量”设置，并全屏显示推送的 240x320 基线 JPEG 相册图片。
