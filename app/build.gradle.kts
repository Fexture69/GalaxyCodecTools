import java.util.Properties

plugins { id("com.android.application") }

val companionDir = rootProject.file("companion")
val companionModule = companionDir.resolve("module")
val companionProperties = Properties().apply {
    companionModule.resolve("module.prop").reader(Charsets.UTF_8).use(::load)
}
val companionAssets = layout.buildDirectory.dir("generated/companionAssets")

val signingProperties = providers.environmentVariable("GALAXY_CODEC_SIGNING_PROPERTIES").orNull?.let { path ->
    Properties().apply { file(path).reader(Charsets.UTF_8).use(::load) }
}

android {
    namespace = "net.ryuya_dev.galaxycodectools"
    compileSdk { version = release(37) { minorApiLevel = 2 } }
    buildToolsVersion = "37.0.0"
    ndkVersion = "29.0.13113456"
    externalNativeBuild {
        cmake {
            path = file("src/main/cpp/CMakeLists.txt")
            version = "3.22.1"
        }
    }
    defaultConfig {
        externalNativeBuild {
            cmake {
                abiFilters("arm64-v8a")
                arguments += "-DANDROID_STL=c++_static"
            }
        }
        applicationId = providers.gradleProperty("galaxyCodecAppId").getOrElse("net.ryuya_dev.galaxycodectools")
        minSdk = 34
        targetSdk = 37
        versionCode = providers.gradleProperty("galaxyCodecVersionCode").orNull?.toInt() ?: 84
        versionName = providers.gradleProperty("galaxyCodecVersionName").getOrElse("0.3.43-e2s")
        buildConfigField("String", "COMPANION_MODULE_ID", "\"${companionProperties.getProperty("id")}\"")
        buildConfigField("String", "COMPANION_VERSION_NAME", "\"${companionProperties.getProperty("version")}\"")
        buildConfigField("int", "COMPANION_VERSION_CODE", companionProperties.getProperty("versionCode").toInt().toString())
        ndk {
            abiFilters += "arm64-v8a"
        }
    }
    androidResources {
        // 自アプリの翻訳ロケールのみを保持し、Material / AndroidX の未使用ロケールを除外
        localeFilters += listOf("en", "ja", "ko", "zh-rCN", "zh-rTW", "ru", "pt-rBR", "in", "tr", "es")
    }
    dependenciesInfo {
        includeInApk = false
        includeInBundle = false
    }
    buildFeatures { buildConfig = true }
    sourceSets.getByName("main").assets.directories.add(companionAssets.get().asFile.path)
    buildTypes {
        release {
            isDebuggable = false
            isMinifyEnabled = true
            isShrinkResources = true
            proguardFiles(getDefaultProguardFile("proguard-android-optimize.txt"), "proguard-rules.pro")
            vcsInfo { include = false }
        }
    }
    packaging {
        jniLibs {
            // Vector / ホストプロセスからの直接ロードおよび 16KiB アライメント維持のため非圧縮配置を強制
            useLegacyPackaging = false
        }
        resources {
            // libxposed メタデータ (META-INF/xposed/**) と assets/** を残し、不要なメタデータのみ除外
            excludes +=
                listOf(
                    "DebugProbesKt.bin",
                    "kotlin/**",
                    "kotlin-tooling-metadata.json",
                    "META-INF/*.version",
                    "META-INF/androidx/**",
                    "META-INF/services/kotlinx.*",
                    "META-INF/LICENSE*",
                    "META-INF/NOTICE*",
                    "META-INF/DEPENDENCIES",
                    "META-INF/AL2.0",
                    "META-INF/LGPL2.1",
                    "META-INF/*.kotlin_module",
                    "META-INF/com/android/build/gradle/app-metadata.properties",
                )
        }
    }
    signingProperties?.let { credentials ->
        signingConfigs.create("distribution") {
            storeFile = file(requireNotNull(credentials.getProperty("storeFile")))
            storePassword = requireNotNull(credentials.getProperty("storePassword"))
            keyAlias = requireNotNull(credentials.getProperty("keyAlias"))
            keyPassword = requireNotNull(credentials.getProperty("keyPassword"))
        }
        buildTypes.getByName("release").signingConfig = signingConfigs.getByName("distribution")
    }
    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
}

// NDK の解決とパッチャーの生成はアセットが必要なときだけ行う。
data class CompanionToolchain(val compiler: File, val compilerArgs: List<String>, val strip: File)

// NDK の bin には Linux / macOS ではラッパースクリプト (aarch64-linux-android34-clang++)、
// Windows ではバッチ (.cmd) とネイティブ clang++.exe が入っている。Windows の Exec は
// スクリプトを起動できないため、ホスト側の .exe を使い --target で arm64 Android 34 を指定する。
// Linux / macOS は従来どおりラッパーを使うので挙動は変わらない。
val companionTools = androidComponents.sdkComponents.ndkDirectory.map { ndk ->
    val binDirs = ndk.dir("toolchains/llvm/prebuilt").asFile.listFiles().orEmpty().map { it.resolve("bin") }
    binDirs.firstNotNullOfOrNull { bin ->
        val strip = listOf("llvm-strip.exe", "llvm-strip")
            .map { bin.resolve(it) }
            .firstOrNull { it.canExecute() }
            ?: return@firstNotNullOfOrNull null
        val hostCompiler = listOf("clang++.exe")
            .map { bin.resolve(it) }
            .firstOrNull { it.canExecute() }
        if (hostCompiler != null) {
            CompanionToolchain(hostCompiler, listOf("--target=aarch64-linux-android34"), strip)
        } else {
            bin.resolve("aarch64-linux-android34-clang++")
                .takeIf { it.canExecute() }
                ?.let { CompanionToolchain(it, emptyList(), strip) }
        }
    } ?: error("NDK に arm64 用のコンパイラと llvm-strip が見つかりません")
}
val companionBinary = layout.buildDirectory.file("intermediates/companion/codec_patcher")
val compileCompanionPatcher = tasks.register<Exec>("compileCompanionPatcher") {
    val sources = listOf("codec_patcher", "patch_bt_audio_hal", "patch_bt_nvm", "patch_audio_policy")
        .map { companionDir.resolve("patcher/$it.cpp") }
    val toolchain = companionTools.get()
    val compiler = toolchain.compiler
    inputs.files(sources, compiler)
    outputs.file(companionBinary)
    commandLine(compiler, *toolchain.compilerArgs.toTypedArray(),
        "-std=c++20", "-O2", "-Wall", "-Wextra", "-Werror", "-static-libstdc++",
        "-Wl,-z,max-page-size=16384", *sources.toTypedArray(), "-o", companionBinary.get().asFile)
}
val stripCompanionPatcher = tasks.register<Exec>("stripCompanionPatcher") {
    val strip = companionTools.get().strip
    val binary = layout.buildDirectory.file("intermediates/companion/stripped/codec_patcher")
    inputs.files(compileCompanionPatcher, strip)
    outputs.file(binary)
    commandLine(strip, "-o", binary.get().asFile, companionBinary.get().asFile)
}
val packageCompanionAsset = tasks.register<Zip>("packageCompanionAsset") {
    archiveFileName.set("aptx_adaptive_companion.zip")
    destinationDirectory.set(companionAssets.map { it.dir("companion") })
    from(companionModule) {
        include("module.prop")
        filePermissions { unix("0644") }
    }
    from(companionModule) {
        include("customize.sh", "post-fs-data.sh", "service.sh", "uninstall.sh", "qhs.sh", "apm.sh", "audio.sh", "live_apply.sh")
        filePermissions { unix("0755") }
    }
    from(stripCompanionPatcher) {
        into("bin")
        filePermissions { unix("0755") }
    }
}
tasks.configureEach {
    if ((name.startsWith("merge") && name.endsWith("Assets")) ||
        (name.startsWith("lint") && name.contains("Analyze")) ||
        (name.startsWith("generate") && name.contains("Lint"))) {
        dependsOn(packageCompanionAsset)
    }
}

dependencies {
    implementation("com.google.android.material:material:1.14.0")
    implementation("dev.ryuya.xposedkit:xposed-runtime-kit:0.2.2")
    implementation("org.luckypray:dexkit:2.3.1")
    compileOnly("io.github.libxposed:api:102.0.0")
    implementation("io.github.libxposed:service:102.0.0")
    testImplementation("junit:junit:4.13.2")
}
