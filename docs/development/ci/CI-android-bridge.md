<p align="right">
  <a href="CI-android-bridge.zh_CN.md">简体中文</a> · <strong>English</strong>
</p>

# Android Bridge Signing

`.github/workflows/android-bridge.yml` builds the signed AI Passport Bridge release APK. It runs on manual dispatch, on pushes to `main` that change `ai-passport-bridge/**` or the workflow, and on `v*-ai-passport-bridge` tags. Pull requests do not run it because secrets are unavailable to fork pull requests.

## Repository secrets

Add these four Actions secrets under repository **Settings → Secrets and variables → Actions**:

| Secret | Value |
| --- | --- |
| `AIPASSPORT_KEYSTORE_BASE64` | Base64 of `ai-passport-bridge/keystore/aipassport-bridge.keystore` |
| `AIPASSPORT_KEYSTORE_PASSWORD` | `storePassword` from `keystore.properties` |
| `AIPASSPORT_KEY_ALIAS` | `keyAlias` from `keystore.properties` |
| `AIPASSPORT_KEY_PASSWORD` | `keyPassword` from `keystore.properties` |

Generate the single-line base64 value into a local file, then copy the file contents into the secret without pasting them into issues, chat, or logs:

```bash
openssl base64 -A -in ai-passport-bridge/keystore/aipassport-bridge.keystore -out /tmp/aipassport-bridge.keystore.b64
```

Delete that temporary file and keep a secure backup after setting the secret. Use the same keystore and alias for every release; changing them requires Android users to uninstall the previous app before installing an upgrade. Never commit the keystore or passwords to git history.

## Workflow behavior

The workflow checks out the repository, sets up JDK 17, decodes the keystore into `$RUNNER_TEMP` with owner-only permissions, and runs `./gradlew --no-daemon :app:assembleRelease`. The Gradle build consumes the `AIPASSPORT_KEYSTORE`, `AIPASSPORT_KEYSTORE_PASSWORD`, `AIPASSPORT_KEY_ALIAS`, and `AIPASSPORT_KEY_PASSWORD` environment overrides from `app/build.gradle.kts`, so no signing file is written into the repository workspace. A missing secret fails the job with an explicit error before the build starts.

The signed `app-release.apk` is uploaded as the `ai-passport-bridge-<run_id>` artifact for seven days. The workflow has `contents: read` and does not publish a GitHub Release; download the APK from the Actions run or attach it to a release manually.

All Actions are pinned to full commit SHAs. The workflow file is the source of truth; update this page when its triggers, inputs, or outputs change.
