[English](README.md) · **简体中文**

此目录保存 AI Passport Bridge 的签名配置。

- `aipassport-bridge.keystore` 和 `keystore.properties` **不会**提交（见 `.gitignore`），请妥善备份。
- `keystore.properties` 键：`storeFile`、`storePassword`、`keyAlias`、`keyPassword`。非绝对路径相对于此目录解析。
- 环境变量覆盖：`AIPASSPORT_KEYSTORE`、`AIPASSPORT_KEYSTORE_PASSWORD`、`AIPASSPORT_KEY_ALIAS`、`AIPASSPORT_KEY_PASSWORD`。
- 每次发布必须使用相同的 keystore 和别名，否则 Android 需要先卸载再安装。
- 可用以下命令生成新的 keystore：`keytool -genkeypair -keystore aipassport-bridge.keystore -alias aipassportbridge -keyalg RSA -keysize 2048 -validity 10000`。
