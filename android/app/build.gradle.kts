// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

import org.jetbrains.kotlin.gradle.dsl.JvmTarget

plugins {
    alias(libs.plugins.android.application)
    alias(libs.plugins.kotlin.android)
    alias(libs.plugins.kotlin.compose)
}

val projectYmlText = providers
    .fileContents(layout.projectDirectory.file("../../project.yml"))
    .asText
    .get()

val marketingVersion = Regex("MARKETING_VERSION:\\s*\"([^\"]+)\"")
    .find(projectYmlText)
    ?.groupValues
    ?.get(1)
    ?: error("MARKETING_VERSION not found in ../../project.yml")

// Monotonic Play Store versionCode derived from major.minor.patch:
//   major * 1_000_000 + minor * 100 + patch
// Examples: 0.10.0 -> 1000, 0.10.1 -> 1001, 0.11.0 -> 1100, 1.0.0 -> 1000000.
// Supports minor in 0..9999 and patch in 0..99 so versionCode always grows with MARKETING_VERSION.
val versionParts = marketingVersion.split('.').map { it.toInt() }
require(versionParts.size in 2..3) { "Unexpected MARKETING_VERSION: $marketingVersion" }
val versionMajor = versionParts[0]
val versionMinor = versionParts[1]
val versionPatch = versionParts.getOrElse(2) { 0 }
require(versionMajor >= 0 && versionMinor in 0..9999 && versionPatch in 0..99) {
    "MARKETING_VERSION out of versionCode range: $marketingVersion"
}
val derivedVersionCode = versionMajor * 1_000_000 + versionMinor * 100 + versionPatch

val samplesAssetsRoot = layout.buildDirectory.dir("generated/netloomSamples")

val syncSamples by tasks.registering(Sync::class) {
    from(file("../../samples")) {
        include(
            "pic_programmer.kicad_pcb",
            "pic_programmer.kicad_sch",
            "pic_sockets.kicad_sch",
            "ecc83-pp.kicad_pcb",
            "netloom_test.kicad_mod",
            "testlib/**",
        )
    }
    includeEmptyDirs = false
    into(samplesAssetsRoot.map { it.dir("samples") })
}

android {
    namespace = "io.github.hitaf001.netloom"
    compileSdk = 36
    ndkVersion = "28.2.13676358"

    defaultConfig {
        applicationId = "io.github.hitaf001.netloom"
        minSdk = 26
        targetSdk = 36
        versionCode = derivedVersionCode
        versionName = marketingVersion

        ndk {
            abiFilters += listOf("arm64-v8a", "armeabi-v7a", "x86_64")
        }

        externalNativeBuild {
            cmake {
                targets("netloom")
                arguments(
                    "-DANDROID_STL=c++_static",
                    "-DCMAKE_BUILD_TYPE=RelWithDebInfo",
                )
            }
        }
    }

    buildTypes {
        release {
            isMinifyEnabled = false
            proguardFiles(
                getDefaultProguardFile("proguard-android-optimize.txt"),
                "proguard-rules.pro",
            )
        }
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }

    buildFeatures {
        buildConfig = true
        compose = true
    }

    externalNativeBuild {
        cmake {
            path = file("src/main/cpp/CMakeLists.txt")
            version = "3.22.1"
        }
    }

    sourceSets {
        getByName("main") {
            assets.srcDir(samplesAssetsRoot)
        }
    }

    lint {
        abortOnError = true
        warningsAsErrors = false
    }
}

kotlin {
    compilerOptions {
        jvmTarget.set(JvmTarget.JVM_17)
    }
}

tasks.configureEach {
    if (name != syncSamples.name && (name == "preBuild" || name.contains("Assets") || name.contains("Lint") || name.startsWith("lint"))) {
        dependsOn(syncSamples)
    }
}

dependencies {
    implementation(libs.androidx.core.ktx)
    implementation(libs.androidx.activity.compose)
    implementation(libs.androidx.lifecycle.viewmodel.compose)
    implementation(libs.androidx.lifecycle.runtime.compose)
    implementation(platform(libs.androidx.compose.bom))
    implementation(libs.androidx.compose.ui)
    implementation(libs.androidx.compose.ui.graphics)
    implementation(libs.androidx.compose.foundation)
    implementation(libs.androidx.compose.material3)
    implementation(libs.androidx.documentfile)
    implementation(libs.kotlinx.coroutines.android)

    testImplementation(libs.junit)
}
