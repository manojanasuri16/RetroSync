plugins {
    id("com.android.application")
    id("org.jetbrains.kotlin.android")
    id("org.jetbrains.kotlin.plugin.compose") version "2.1.0"
}

android {
    namespace = "com.manojanasuri16.retrosync"
    compileSdk = 35

    defaultConfig {
        applicationId = "com.manojanasuri16.retrosync"
        minSdk = 24
        targetSdk = 35
        versionCode = providers.gradleProperty("retrosync.versionCode").get().toInt()
        versionName = providers.gradleProperty("retrosync.versionName").get()
    }

    signingConfigs {
        // Release key lives outside the repo (~/.gradle/gradle.properties). Falls back to debug signing.
        val storeFile = providers.gradleProperty("RETROSYNC_STORE_FILE").orNull
        if (storeFile != null && file(storeFile).exists()) {
            create("release") {
                this.storeFile = file(storeFile)
                storePassword = providers.gradleProperty("RETROSYNC_STORE_PASSWORD").get()
                keyAlias = providers.gradleProperty("RETROSYNC_KEY_ALIAS").get()
                keyPassword = providers.gradleProperty("RETROSYNC_KEY_PASSWORD").get()
            }
        }
    }

    buildTypes {
        release {
            isMinifyEnabled = true
            isShrinkResources = true
            proguardFiles(getDefaultProguardFile("proguard-android-optimize.txt"), "proguard-rules.pro")
            signingConfig = signingConfigs.findByName("release") ?: signingConfigs.getByName("debug")
        }
    }
    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
    kotlinOptions { jvmTarget = "17" }
    buildFeatures { compose = true }
    packaging { resources.excludes += "/META-INF/{AL2.0,LGPL2.1}" }
}

dependencies {
    implementation(project(":engine"))
    implementation("androidx.core:core-ktx:1.15.0")
    implementation("androidx.activity:activity-compose:1.9.3")
    implementation(platform("androidx.compose:compose-bom:2024.12.01"))
    implementation("androidx.compose.ui:ui")
    implementation("androidx.compose.foundation:foundation")
    implementation("androidx.compose.material3:material3")
    implementation("com.google.zxing:core:3.5.3")
}
