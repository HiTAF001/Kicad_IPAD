// Netloom - PCB design for Android
// Copyright (C) 2026 Fatih Yenigün. Licensed under the GNU GPL v3 or later.

import javax.inject.Inject
import org.gradle.api.DefaultTask
import org.gradle.api.file.ConfigurableFileCollection
import org.gradle.api.file.DirectoryProperty
import org.gradle.api.file.FileSystemOperations
import org.gradle.api.tasks.InputDirectory
import org.gradle.api.tasks.InputFiles
import org.gradle.api.tasks.OutputDirectory
import org.gradle.api.tasks.PathSensitive
import org.gradle.api.tasks.PathSensitivity
import org.gradle.api.tasks.TaskAction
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

abstract class SyncSamplesTask : DefaultTask() {
    @get:InputDirectory
    @get:PathSensitive(PathSensitivity.RELATIVE)
    abstract val sourceDir: DirectoryProperty

    @get:OutputDirectory
    abstract val outputDir: DirectoryProperty

    @get:Inject
    abstract val fileSystemOperations: FileSystemOperations

    @TaskAction
    fun syncSamples() {
        val src = sourceDir.get().asFile
        val dst = outputDir.get().asFile
        fileSystemOperations.sync {
            from(src) {
                include(
                    "pic_programmer.kicad_pcb",
                    "pic_programmer.kicad_sch",
                    "pic_sockets.kicad_sch",
                    "ecc83-pp.kicad_pcb",
                    "usb-pair.kicad_*",
                    "netloom_test.kicad_mod",
                    "testlib/**",
                    "libs/**",
                    "3d_shapes/**",
                )
                into("samples")
            }
            includeEmptyDirs = false
            into(dst)
        }
    }
}

/** The library packs (tools/library/README.md); the app works without them, with a picked folder. */
abstract class SyncLibraryPacksTask : DefaultTask() {
    @get:InputFiles
    @get:PathSensitive(PathSensitivity.RELATIVE)
    abstract val packs: ConfigurableFileCollection

    @get:OutputDirectory
    abstract val outputDir: DirectoryProperty

    @get:Inject
    abstract val fileSystemOperations: FileSystemOperations

    @TaskAction
    fun syncPacks() {
        if (packs.isEmpty) {
            logger.warn("w: no library packs in the library folder: the app is built without KiCad's footprints")
        }
        fileSystemOperations.sync {
            from(packs) { into("library") }
            into(outputDir)
        }
    }
}

// -Pnetloom.libraryDir=<folder>, else <repository>/library-packs
val libraryPacks = fileTree(
    providers.gradleProperty("netloom.libraryDir").orNull ?: rootDir.resolve("../library-packs"),
) { include("*.nlpack") }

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

    // stored as they are, so that the app can map them
    androidResources {
        noCompress += "nlpack"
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

    lint {
        abortOnError = true
        warningsAsErrors = false
    }
}

androidComponents {
    onVariants { variant ->
        val variantName = variant.name.replaceFirstChar { it.uppercaseChar() }
        val syncTask = tasks.register<SyncSamplesTask>("sync${variantName}Samples") {
            sourceDir.set(layout.projectDirectory.dir("../../samples"))
        }
        variant.sources.assets?.addGeneratedSourceDirectory(
            syncTask,
            SyncSamplesTask::outputDir,
        )

        val packTask = tasks.register<SyncLibraryPacksTask>("sync${variantName}LibraryPacks") {
            packs.from(libraryPacks)
        }
        variant.sources.assets?.addGeneratedSourceDirectory(
            packTask,
            SyncLibraryPacksTask::outputDir,
        )
    }
}

kotlin {
    compilerOptions {
        jvmTarget.set(JvmTarget.JVM_17)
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
