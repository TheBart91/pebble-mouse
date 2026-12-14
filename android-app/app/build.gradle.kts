import java.util.Properties

plugins {
    id("com.android.application")
    id("org.jetbrains.kotlin.android")
}

android {
    namespace = "it.bart.pebblemouse"
    compileSdk = 36

    defaultConfig {
        applicationId = "it.bart.pebblemouse"
        // Android 11+: S25+ e Tab S9 Ultra sono ben oltre.
        minSdk = 30
        targetSdk = 36
        versionCode = 2
        versionName = "1.1.0"
    }

    // Firma della versione di rilascio: i dati stanno fuori dal progetto (mai su git),
    // in Documenti/PebbleMouse-firma/keystore.properties oppure nel file indicato
    // dalla variabile d'ambiente PEBBLEMOUSE_KEYSTORE. Senza, la release resta non firmata.
    val ksProps = file(System.getenv("PEBBLEMOUSE_KEYSTORE")
        ?: "${System.getProperty("user.home")}/Documents/PebbleMouse-firma/keystore.properties")
    signingConfigs {
        if (ksProps.exists()) {
            val p = Properties().apply { ksProps.inputStream().use { load(it) } }
            create("release") {
                storeFile = file(p.getProperty("storeFile"))
                storePassword = p.getProperty("storePassword")
                keyAlias = p.getProperty("keyAlias")
                keyPassword = p.getProperty("keyPassword")
            }
        }
    }

    buildTypes {
        release {
            isMinifyEnabled = false
            signingConfig = signingConfigs.findByName("release")
        }
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
}

kotlin {
    jvmToolchain(17)
}

dependencies {
    // Server WebSocket leggero, senza altre dipendenze oltre a slf4j-api.
    implementation("org.java-websocket:Java-WebSocket:1.6.0")
    // Ricezione dei messaggi dell'orologio direttamente dall'app Pebble (PebbleKit Android 2).
    implementation("io.rebble.pebblekit2:client:1.2.0")
}
