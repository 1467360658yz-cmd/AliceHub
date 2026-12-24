# ProGuard / R8 rules for AliceHub (Android)

# Preserve readable stack traces for ErrorReportKit crash logs.
-keepattributes SourceFile,LineNumberTable

# SDL2 Java bridge classes invoked from libSDL2.so via JNI FindClass/GetMethodID/RegisterNatives.
-keep class org.libsdl.app.** { *; }

# SDL.java probes optional ReLinker via reflection inside a try/catch block.
-dontwarn com.getkeepsafe.relinker.**

# Keep all app classes declaring native (Kotlin external) methods and their exact JNI signatures.
-keepclasseswithmembers,includedescriptorclasses class io.github.kichikuou.xsystem4.** {
    native <methods>;
}

# libxsystem4 returns the completed sample buffer to the SDL Activity by name.
-keepclassmembers class io.github.kichikuou.xsystem4.System4RenderActivity {
    public void onRenderTestComplete(int[], java.lang.String);
    public void onRenderTestPhase(int);
}

# XSystem4Activity methods invoked from native engines (xsystem35, system3) via JNI GetMethodID.
-keepclassmembers class io.github.kichikuou.xsystem4.XSystem4Activity {
    public java.lang.String inputString(java.lang.String, int);
    public java.lang.String inputString(java.lang.String, java.lang.String, int);
    public int inputNumber(java.lang.String, int, int, int);
    public void midiStart(java.lang.String, int);
    public void midiStop();
    public void midiPause();
    public void midiUnpause();
    public void midiSetVolume(float);
    public void midiFadeStart(int, float, boolean);
    public boolean midiIsFading();
    public int midiCurrentPosition();
}

# ArchiveExtractor JNI callback interface and concrete implementations invoked from libarchive_jni.so
# via GetObjectClass + GetMethodID on the callback instance.
-keep interface io.github.kichikuou.xsystem4.ArchiveExtractor$NativeCallback {
    public java.lang.String onEntry(byte[], long);
    public void onProgress(long);
}
-keepclassmembers class * implements io.github.kichikuou.xsystem4.ArchiveExtractor$NativeCallback {
    public java.lang.String onEntry(byte[], long);
    public void onProgress(long);
}

# AiTranslateBridge JNI callbacks invoked from xsystem4, xsystem35, and system3 via GetStaticMethodID.
-keep class io.github.kichikuou.xsystem4.AiTranslateBridge {
    public static byte[] translateForInject(byte[], boolean);
    public static byte[] beginTranslateForInject(byte[], boolean);
    public static byte[] pollTranslateForInject(byte[]);
    public static void prefetchBatchForInject(byte[], boolean);
}

# HttpDownloaderBridge JNI callbacks invoked from xsystem4 HTTPDownloader HLL via GetStaticMethodID.
-keep class io.github.kichikuou.xsystem4.HttpDownloaderBridge {
    public static byte[] request(int, byte[], byte[]);
    public static void cancel(int);
}

# Android 15 (API 35) invokes Service.onTimeout(int, int) on dataSync FGS timeout;
# preserve it when compiling against API 34 so R8 does not strip or obfuscate it.
-keepclassmembers class io.github.kichikuou.xsystem4.InstallForegroundService {
    public void onTimeout(int, int);
}
