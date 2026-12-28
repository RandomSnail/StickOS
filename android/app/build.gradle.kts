plugins {
    id("com.android.application")
}

android {
    namespace = "com.stickos.studio"
    compileSdk = 35

    defaultConfig {
        applicationId = "com.stickos.studio"
        minSdk = 26
        targetSdk = 35
        versionCode = 230
        versionName = "2.3.0"
    }

    buildTypes {
        release {
            isMinifyEnabled = false
            signingConfig = signingConfigs.getByName("debug")
        }
        debug {
            isMinifyEnabled = false
        }
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
}

val syncStudioAssets by tasks.registering(Sync::class) {
    from(rootProject.file("../studio"))
    into(layout.projectDirectory.dir("src/main/assets/studio"))
}

tasks.named("preBuild") {
    dependsOn(syncStudioAssets)
}

dependencies {
    implementation("androidx.appcompat:appcompat:1.7.0")
    implementation("androidx.webkit:webkit:1.12.1")
    implementation("com.github.mik3y:usb-serial-for-android:3.8.1")
}
