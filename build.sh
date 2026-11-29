#!/bin/bash
# Build Tafel: native engine (NDK clang, armeabi-v7a NEON, API 19) + Java (javac/dx, no Gradle) -> build/tafel.apk
# Same raw-tools approach as the UNIQLO kiosk (dx under JDK 17; javac -bootclasspath android-19).
set -e
cd "$(dirname "$0")"
ANDROID_HOME=${ANDROID_HOME:-$HOME/Library/Android/sdk}
BT="$ANDROID_HOME/build-tools/34.0.0"
DX="$ANDROID_HOME/build-tools/30.0.3/dx"
AJAR="$ANDROID_HOME/platforms/android-19/android.jar"
NDK="$ANDROID_HOME/ndk/android-ndk-r25c"
TC="$NDK/toolchains/llvm/prebuilt/darwin-x86_64/bin"
JAVA17=${JAVA17:-$(/usr/libexec/java_home -v 17 2>/dev/null)}
OUT=build
VCODE="${VCODE:-1}"; VNAME="${VNAME:-1.0}"
mkdir -p "$OUT/gen" "$OUT/obj" "$OUT/dex" "$OUT/lib/armeabi-v7a" "$OUT/nobj"
rm -rf "$OUT/gen"/* "$OUT/obj"/* "$OUT/dex"/*

echo "[1/7] native"
CXX="$TC/armv7a-linux-androideabi19-clang++"
CFLAGS="-std=c++17 -O3 -ffast-math -fno-finite-math-only -mfpu=neon -mfloat-abi=softfp -fPIC -fvisibility=hidden -DNDEBUG -Ijni/core -Wno-unused-command-line-argument"
OBJS=""
for f in jni/core/*.cpp $(find jni/mods -name '*.cpp'); do
  o="$OUT/nobj/$(echo "$f" | tr '/' '_').o"
  # rebuild when the source or any header is newer
  if [ ! -f "$o" ] || [ "$f" -nt "$o" ] || [ -n "$(find jni -name '*.h' -newer "$o" | head -1)" ]; then
    $CXX $CFLAGS -c "$f" -o "$o" &
  fi
  OBJS="$OBJS $o"
done
wait
for o in $OBJS; do [ -f "$o" ] || { echo "native compile failed"; exit 1; }; done
$CXX -shared -o "$OUT/lib/armeabi-v7a/libtafel.so" $OBJS -static-libstdc++ -lOpenSLES -llog -landroid -Wl,--no-undefined -Wl,-z,noexecstack
"$TC/llvm-strip" --strip-unneeded "$OUT/lib/armeabi-v7a/libtafel.so"

echo "[2/7] aapt2 compile"
"$BT/aapt2" compile --dir res -o "$OUT/res.zip"
echo "[3/7] aapt2 link"
"$BT/aapt2" link -o "$OUT/base.apk" -I "$AJAR" --manifest AndroidManifest.xml --java "$OUT/gen" "$OUT/res.zip" \
    -A assets --min-sdk-version 19 --target-sdk-version 19 --version-code "$VCODE" --version-name "$VNAME" --no-version-vectors
echo "[4/7] javac"
find src "$OUT/gen" -name '*.java' > "$OUT/srcs.txt"
javac -source 8 -target 8 -encoding UTF-8 -Xlint:-options -nowarn -bootclasspath "$AJAR" -d "$OUT/obj" @"$OUT/srcs.txt"
echo "[5/7] dx"
JAVA_HOME="$JAVA17" "$DX" --dex --min-sdk-version=19 --output="$OUT/dex/classes.dex" "$OUT/obj"
echo "[6/7] assemble"
cp "$OUT/base.apk" "$OUT/app.unsigned.apk"
( cd "$OUT/dex" && zip -q -X "../app.unsigned.apk" classes.dex )
( cd "$OUT" && zip -q -X -0 app.unsigned.apk lib/armeabi-v7a/libtafel.so )
"$BT/zipalign" -f -p 4 "$OUT/app.unsigned.apk" "$OUT/app.aligned.apk"
echo "[7/7] sign"
KS=debug.keystore; [ -f "$KS" ] || KS="$HOME/tafel/debug.keystore"
"$BT/apksigner" sign --ks "$KS" --ks-pass pass:android --min-sdk-version 19 --out "$OUT/tafel.apk" "$OUT/app.aligned.apk"
echo "BUILT: $OUT/tafel.apk"
