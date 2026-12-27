#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "$0")" && pwd)"
SDK="${ANDROID_HOME:-${ANDROID_SDK_ROOT:-$HOME/Android/Sdk}}"
BUILD_TOOLS="${BUILD_TOOLS:-$SDK/build-tools/35.0.0}"
PLATFORM_JAR="${PLATFORM_JAR:-$SDK/platforms/android-35/android.jar}"
NDK="${NDK:-$SDK/ndk/28.2.13676358}"
ABIS="${ABIS:-arm64-v8a armeabi-v7a x86_64}"
OUT="$ROOT/build"
APK_OUT="$ROOT/LyricsDigger.apk"
KEYSTORE="${KEYSTORE:-$HOME/.android/debug.keystore}"

rm -rf "$OUT"
mkdir -p "$OUT/gen" "$OUT/obj" "$OUT/dex" "$OUT/res" "$OUT/stage/lib"

# 1. Compile and link Android resources.
"$BUILD_TOOLS/aapt2" compile --dir "$ROOT/res" -o "$OUT/res/compiled.zip"
"$BUILD_TOOLS/aapt2" link \
    -o "$OUT/unaligned.apk" \
    -I "$PLATFORM_JAR" \
    --manifest "$ROOT/AndroidManifest.xml" \
    --java "$OUT/gen" \
    "$OUT/res/compiled.zip"

# 2. Compile Java shell -> DEX.
javac --release 11 -cp "$PLATFORM_JAR" -d "$OUT/obj" \
    "$OUT/gen/com/lyricsdigger/app/R.java" \
    "$ROOT/java/com/lyricsdigger/app/MainActivity.java"
"$BUILD_TOOLS/d8" --min-api 24 --lib "$PLATFORM_JAR" --output "$OUT/dex" \
    $(find "$OUT/obj" -name '*.class')

# 3. Build stripped C++17 native libraries with static libc++.
for ABI in $ABIS; do
    cmake -S "$ROOT" -B "$OUT/cmake-$ABI" -G Ninja \
        -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" \
        -DANDROID_ABI="$ABI" \
        -DANDROID_PLATFORM=android-24 \
        -DANDROID_STL=c++_static \
        -DCMAKE_BUILD_TYPE=Release
    cmake --build "$OUT/cmake-$ABI"
    mkdir -p "$OUT/stage/lib/$ABI"
    cp "$OUT/cmake-$ABI/liblyricsdigger.so" "$OUT/stage/lib/$ABI/liblyricsdigger.so"
done

# 4. Package classes.dex and .so libraries (stored uncompressed for extractNativeLibs=false).
cp "$OUT/dex/classes.dex" "$OUT/stage/classes.dex"
(
    cd "$OUT/stage"
    zip -0 -r "$OUT/unaligned.apk" classes.dex lib
)

# 5. Zipalign (page-align stored .so files for Android 15+ 16KB pages).
"$BUILD_TOOLS/zipalign" -P 16 -f 4 "$OUT/unaligned.apk" "$OUT/aligned.apk"

# 6. Sign with debug keystore (create if absent).
if [ ! -f "$KEYSTORE" ]; then
    mkdir -p "$(dirname "$KEYSTORE")"
    keytool -genkeypair -v -keystore "$KEYSTORE" -storepass android -alias androiddebugkey \
        -keypass android -keyalg RSA -keysize 2048 -validity 10000 \
        -dname "CN=Android Debug,O=Android,C=US"
fi
"$BUILD_TOOLS/apksigner" sign \
    --ks "$KEYSTORE" --ks-pass pass:android --key-pass pass:android --ks-key-alias androiddebugkey \
    --out "$APK_OUT" "$OUT/aligned.apk"

"$BUILD_TOOLS/apksigner" verify --print-certs "$APK_OUT"
"$BUILD_TOOLS/zipalign" -c -P 16 4 "$APK_OUT"
ls -lh "$APK_OUT"
