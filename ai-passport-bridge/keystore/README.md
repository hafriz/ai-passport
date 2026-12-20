[简体中文](README.zh_CN.md) · **English**

This folder holds the signing configuration for AI Passport Bridge.

- `aipassport-bridge.keystore` and `keystore.properties` are **not** committed (see `.gitignore`). Back them up securely.
- `keystore.properties` keys: `storeFile`, `storePassword`, `keyAlias`, `keyPassword`. Paths are resolved relative to this folder when not absolute.
- Environment overrides: `AIPASSPORT_KEYSTORE`, `AIPASSPORT_KEYSTORE_PASSWORD`, `AIPASSPORT_KEY_ALIAS`, `AIPASSPORT_KEY_PASSWORD`.
- The same keystore and alias must be used for every release, otherwise Android requires uninstall/reinstall.
- Generate a new keystore with `keytool -genkeypair -keystore aipassport-bridge.keystore -alias aipassportbridge -keyalg RSA -keysize 2048 -validity 10000`.
