#!/usr/bin/env bash
# Build Clash Auto Select Android APK without Gradle (aapt2 + javac + d8 + zipalign + apksigner).
set -euo pipefail
cd "$(dirname "$0")"
ANDROID_DIR="$(pwd)"
TC="../build/android-toolchain"
JDK="$TC/jdk/jdk-17.0.21.1+2"
SDK="$TC/sdk"
BT="$SDK/build-tools/35.0.0"
PLATFORM_JAR="$SDK/platforms/android-35/android.jar"
OUT="../build/android-build"
APK_UNSIGNED="$OUT/ClashAutoSelect-unsigned.apk"
APK_ALIGNED="$OUT/ClashAutoSelect-aligned.apk"
APK_FINAL="../build/ClashAutoSelect.apk"
KEYSTORE="keystore.jks"
KS_PASS="clashautoswitch"
KS_ALIAS="clashautoswitch"

for f in "$JDK/bin/javac.exe" "$BT/aapt2.exe" "$BT/zipalign.exe" "$BT/lib/d8.jar" "$BT/lib/apksigner.jar" "$PLATFORM_JAR"; do
  if [ ! -f "$f" ]; then echo "missing toolchain file: $f" >&2; exit 1; fi
done

if [ ! -f "$KEYSTORE" ]; then
  "$JDK/bin/keytool.exe" -genkeypair -keystore "$KEYSTORE" -storetype PKCS12 \
    -alias "$KS_ALIAS" -keyalg RSA -keysize 2048 -validity 10000 \
    -storepass "$KS_PASS" -keypass "$KS_PASS" \
    -dname "CN=Clash Auto Select, OU=Personal, O=ClashAutoSwitch, L=Local, S=Local, C=CN" >/dev/null 2>&1
  echo "generated keystore: $KEYSTORE"
fi

rm -rf "$OUT"
mkdir -p "$OUT/gen" "$OUT/classes" "$OUT/dex"

echo "[1/6] aapt2 compile/link..."
"$BT/aapt2.exe" compile --dir res -o "$OUT/res.zip"
"$BT/aapt2.exe" link -o "$OUT/base.apk" -I "$PLATFORM_JAR" \
  --manifest AndroidManifest.xml -R "$OUT/res.zip" --java "$OUT/gen" --auto-add-overlay

echo "[2/6] javac..."
OUT_REL="../build/android-build"
find src "$OUT_REL/gen" -name '*.java' > "$OUT/sources.txt"
"$JDK/bin/javac.exe" -encoding UTF-8 -source 8 -target 8 -Xlint:-options \
  -classpath "$PLATFORM_JAR" -d "$OUT/classes" @"$OUT/sources.txt"

echo "[3/6] d8..."
"$JDK/bin/jar.exe" cf "$OUT/classes.jar" -C "$OUT/classes" .
"$JDK/bin/java.exe" -cp "$BT/lib/*" com.android.tools.r8.D8 \
  --lib "$PLATFORM_JAR" --min-api 26 --output "$OUT/dex" "$OUT/classes.jar"

echo "[4/6] package..."
cp "$OUT/base.apk" "$APK_UNSIGNED"
python - "$APK_UNSIGNED" "$OUT/dex/classes.dex" <<'PY'
import sys, zipfile
apk, dex = sys.argv[1], sys.argv[2]
with zipfile.ZipFile(apk, 'a', zipfile.ZIP_DEFLATED) as z:
    z.write(dex, 'classes.dex')
print('added classes.dex')
PY

echo "[5/6] zipalign..."
"$BT/zipalign.exe" -f -p 4 "$APK_UNSIGNED" "$APK_ALIGNED"

echo "[6/6] sign..."
"$JDK/bin/java.exe" -jar "$BT/lib/apksigner.jar" sign \
  --ks "$KEYSTORE" --ks-key-alias "$KS_ALIAS" \
  --ks-pass "pass:$KS_PASS" --key-pass "pass:$KS_PASS" \
  --out "$APK_FINAL" "$APK_ALIGNED"
"$JDK/bin/java.exe" -jar "$BT/lib/apksigner.jar" verify --verbose "$APK_FINAL" | head -n 8

echo "APK OK: $APK_FINAL"
ls -la "$APK_FINAL"
