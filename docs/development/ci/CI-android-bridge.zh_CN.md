<p align="right">
  <strong>简体中文</strong> · <a href="CI-android-bridge.md">English</a>
</p>

# Android Bridge 签名

`.github/workflows/android-bridge.yml` 构建已签名的 AI Passport Bridge release APK。它在手动触发、推送到 `main` 且修改 `ai-passport-bridge/**` 或该 workflow，以及推送 `v*-ai-passport-bridge` tag 时运行。Pull Request 不运行该 workflow，因为 fork PR 无法读取 secrets。

## 仓库 secrets

在仓库的 **Settings → Secrets and variables → Actions** 添加以下四个 Actions secrets：

| Secret | 值 |
| --- | --- |
| `AIPASSPORT_KEYSTORE_BASE64` | `ai-passport-bridge/keystore/aipassport-bridge.keystore` 的 Base64 编码 |
| `AIPASSPORT_KEYSTORE_PASSWORD` | `keystore.properties` 中的 `storePassword` |
| `AIPASSPORT_KEY_ALIAS` | `keystore.properties` 中的 `keyAlias` |
| `AIPASSPORT_KEY_PASSWORD` | `keystore.properties` 中的 `keyPassword` |

先将单行 Base64 值生成到本地文件，再把文件内容复制到 secret，不要粘贴到 issue、聊天或日志中：

```bash
openssl base64 -A -in ai-passport-bridge/keystore/aipassport-bridge.keystore -out /tmp/aipassport-bridge.keystore.b64
```

设置 secret 后删除该临时文件，并保留一份安全备份。每次发布必须使用相同的 keystore 和别名；更换它们会要求 Android 用户先卸载旧应用才能安装升级。切勿把 keystore 或密码提交到 git 历史。

## Workflow 行为

该 workflow 会检出仓库、安装 JDK 17、将 keystore 解码到仅当前用户可读的 `$RUNNER_TEMP` 路径，然后运行 `./gradlew --no-daemon :app:assembleRelease`。Gradle 构建通过 `app/build.gradle.kts` 读取 `AIPASSPORT_KEYSTORE`、`AIPASSPORT_KEYSTORE_PASSWORD`、`AIPASSPORT_KEY_ALIAS` 和 `AIPASSPORT_KEY_PASSWORD` 环境变量覆盖值，因此不会在仓库工作区写入签名文件。缺少任一 secret 时，任务会在构建开始前以明确错误失败。

已签名的 `app-release.apk` 会作为 `ai-passport-bridge-<run_id>` artifact 上传并保留七天。该 workflow 只有 `contents: read` 权限，不会创建 GitHub Release；请从 Actions 运行记录下载 APK，或手动上传到 release。

所有 Actions 均固定到完整 commit SHA。workflow 文件是事实来源；当其触发条件、输入或输出变化时，请同步更新本页。
