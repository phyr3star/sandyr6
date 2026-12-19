plugins {
    id("com.android.application")
    id("org.jetbrains.kotlin.android")
}

android {
    namespace = "com.sandyr6.halotcompanion"
    compileSdk = 35
    ndkVersion = "27.2.12479018"

    defaultConfig {
        applicationId = "com.sandyr6.halotcompanion"
        minSdk = 26
        targetSdk = 35 // Android 15 (vivo V60 Lite 5G / Funtouch OS 15)
        versionCode = 6
        versionName = "0.7-hotfix-android"

        ndk {
            // Strictly arm64-v8a for MediaTek Dimensity 7360-Turbo (4x Cortex-A78 @ 2.5GHz + 4x Cortex-A55 @ 2.0GHz)
            abiFilters += listOf("arm64-v8a")
        }

        externalNativeBuild {
            cmake {
                cppFlags += listOf(
                    "-std=c++20",
                    "-O3",
                    "-march=armv8.2-a+fp16+dotprod+crc",
                    "-mtune=cortex-a78"
                )
                arguments += listOf("-DANDROID_STL=c++_shared")
            }
        }
    }

    buildTypes {
        release {
            isMinifyEnabled = false
        }
    }

    externalNativeBuild {
        cmake {
            path = file("src/main/cpp/CMakeLists.txt")
            version = "3.22.1"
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
    implementation("androidx.core:core-ktx:1.15.0")
    implementation("androidx.appcompat:appcompat:1.7.0")
    implementation("com.google.android.material:material:1.12.0")
}
