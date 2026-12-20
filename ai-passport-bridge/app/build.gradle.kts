import java.util.Properties

plugins {
    id("com.android.application")
    id("org.jetbrains.kotlin.android")
}

val keystoreDir = rootProject.file("keystore")
val keystoreProps = Properties().also { props ->
    val file = File(keystoreDir, "keystore.properties")
    if (file.isFile) file.inputStream().use { props.load(it) }
}

fun signingValue(key: String, env: String): String? =
    System.getenv(env)?.takeIf { it.isNotBlank() }
        ?: keystoreProps.getProperty(key)?.takeIf { it.isNotBlank() }

android {
    namespace = "com.folotoy.aipassportbridge"
    compileSdk = 34

    signingConfigs {
        create("release") {
            val storePath = signingValue("storeFile", "AIPASSPORT_KEYSTORE") ?: "aipassport-bridge.keystore"
            val store = File(storePath)
            storeFile = if (store.isAbsolute) store else File(keystoreDir, storePath)
            storePassword = signingValue("storePassword", "AIPASSPORT_KEYSTORE_PASSWORD")
            keyAlias = signingValue("keyAlias", "AIPASSPORT_KEY_ALIAS")
            keyPassword = signingValue("keyPassword", "AIPASSPORT_KEY_PASSWORD")
        }
    }

    defaultConfig {
        applicationId = "com.folotoy.aipassportbridge"
        minSdk = 26
        targetSdk = 34
        versionCode = 1
        versionName = "1.0.0"
    }

    buildTypes {
        debug {
            signingConfig = signingConfigs.getByName("release")
        }
        release {
            isMinifyEnabled = false
            signingConfig = signingConfigs.getByName("release")
            proguardFiles(getDefaultProguardFile("proguard-android-optimize.txt"))
        }
    }
    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
    kotlinOptions {
        jvmTarget = "17"
    }
}

dependencies {
    implementation("androidx.core:core-ktx:1.13.1")
    implementation("androidx.appcompat:appcompat:1.7.0")
    implementation("com.google.android.material:material:1.12.0")
    implementation("androidx.lifecycle:lifecycle-runtime-ktx:2.8.4")
    implementation("com.squareup.okhttp3:okhttp:4.12.0")
    implementation("org.jetbrains.kotlinx:kotlinx-coroutines-android:1.8.1")
}
