[English](README.md) · **简体中文**

# AI Passport Bridge（Android）

FoloToy AI Passport OpenCode 徽章的极简 Android 应用。

## 功能
- **保存配置到徽章**：通过 BLE NUS 发送 Wi-Fi 和 OpenCode 配置 `{"type":"config","v":1,...}`（与 `../host/configure_badge.py` 相同），并显示 `config_ack`。
- **实时桥接**：使用 HTTP Basic 认证（`opencode` 和密码）轮询 OpenCode（`/session`、`/session/status`、`/permission`、`/question`、`/session/:id/message`），将快照 JSON 写入 NUS RX（与 `../host/opencode_bridge.py` 相同）。只读，不会批准权限或回答问题。

## 使用
1. 在 Android 蓝牙设置中配对徽章（`OpenCode-XXYYZZ`，输入徽章上显示的 6 位配对码）。
2. 从 GitHub release 安装 APK，或在 Android Studio 中打开 `ai-passport-bridge/` 并在手机（Android 8+）上运行。
3. 填写 Wi-Fi（2.4 GHz）、OpenCode URL（`http://<LAN-IP>:4096`，手机可访问）、密码和间隔，点击 **Save config to badge**。
4. 可选：点击 **Start bridge** 通过 BLE 从手机推送实时 OpenCode 状态（需保持应用运行）。如果徽章 Wi-Fi 配置可用则不需要。

## 构建
签名使用 `keystore/keystore.properties`（不提交）和本地 keystore；参见 `keystore/README.zh_CN.md`。使用 `./gradlew :app:assembleRelease` 构建。每次升级都使用相同的 keystore 和 `applicationId`，这样 Android 可以直接覆盖安装而无需卸载。

## 说明
- OpenCode 服务器必须监听局域网地址（不能仅 `127.0.0.1`），并且防火墙需允许 4096 端口。
- 为方便使用，设置和密码保存在手机本地 SharedPreferences 中。
- 名称和头像由官方 FoloToy AI Passport 应用（TRAECARD）设置，不由本桥接应用设置。
