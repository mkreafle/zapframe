plugins { id("com.android.application") }
android {
    namespace = "net.shadoworks.zapper.tv"
    compileSdk { version = release(37) { minorApiLevel = 2 } }
    defaultConfig {
        applicationId = "net.shadoworks.zapper.tv"
        minSdk = 25
        targetSdk = 34
        versionCode = 17
        versionName = "1.7.0"
        ndk { abiFilters += listOf("armeabi-v7a", "arm64-v8a") }
    }
    // One key signs both kinds of build, so either installs over the other. It lives outside the project.
    val key = file("/key/zapper-tv.jks")
    signingConfigs { if (key.exists()) create("zapper") { storeFile = key; storePassword = file("/key/password").readText().trim(); keyAlias = "zapper"; keyPassword = storePassword } }
    buildTypes {
        debug { ndk { abiFilters += "x86_64" }; signingConfigs.findByName("zapper")?.let { signingConfig = it } }
        release { isMinifyEnabled = true; isShrinkResources = true; proguardFiles(getDefaultProguardFile("proguard-android-optimize.txt"), "keep.pro"); signingConfig = signingConfigs.findByName("zapper"); vcsInfo { include = false } }
    }
    compileOptions { sourceCompatibility = JavaVersion.VERSION_17; targetCompatibility = JavaVersion.VERSION_17 }
    lint { checkReleaseBuilds = false }
}
dependencies {
    implementation("androidx.media3:media3-exoplayer:1.9.0")
    implementation("androidx.media3:media3-exoplayer-hls:1.9.0")
    implementation("androidx.media3:media3-ui:1.9.0")
    implementation("org.jellyfin.media3:media3-ffmpeg-decoder:1.9.0+1") // Dolby and MP2 sound
    implementation("androidx.core:core:1.17.0")
    testImplementation("junit:junit:4.13.2")
    testImplementation("org.json:json:20240303")
}
