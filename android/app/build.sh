#!/bin/bash
# SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
# SPDX-FileCopyrightText: 2026 Manoj Bhat
# Build BITTI.apk without Gradle: aapt -> javac -> d8 -> zip -> zipalign -> apksigner
# Needs: JDK 17+, ANDROID_JAR (platform android-36 android.jar), BUILD_TOOLS (Android build-tools dir with aapt, d8, zipalign, apksigner)
set -e
R="$(cd "$(dirname "$0")/../.." && pwd)"; A=$R/android; APP=$A/app; B=$R/build/android/apk; OUT=$R/build/android
JAR=${ANDROID_JAR:?set ANDROID_JAR to platforms/android-36/android.jar}; BT=${BUILD_TOOLS:?set BUILD_TOOLS to the build-tools directory}; export PATH=$BT:$PATH
rm -rf $B; mkdir -p $B/gen $B/classes $B/lib/arm64-v8a
aapt package -f -M $APP/AndroidManifest.xml -S $APP/res -I $JAR -J $B/gen --min-sdk-version 26 --target-sdk-version 35 --version-code 217 --version-name 2.1.7 -F $B/base.apk
javac -nowarn -Xlint:-options -source 8 -target 8 -bootclasspath $JAR -d $B/classes $(find $B/gen -name R.java) $APP/src/com/manojbhat/bitti/*.java
mkdir -p $B/dexout; d8 --release --min-api 26 --lib $JAR --output $B/dexout $(find $B/classes -name "*.class"); cp $B/dexout/classes.dex $B/classes.dex
cp $OUT/libbitti.so $B/lib/arm64-v8a/libbitti.so
cd $B
cp base.apk unsigned.apk
zip -q -j unsigned.apk classes.dex
zip -q unsigned.apk lib/arm64-v8a/libbitti.so
zipalign -f -p 4 unsigned.apk aligned.apk
# Signing: BITTI_KEYSTORE / BITTI_KS_PASS for release; otherwise a throw-away local debug key.
KS=${BITTI_KEYSTORE:-$R/build/debug.jks}; PW=${BITTI_KS_PASS:-android-debug}; export PW
[ -f "$KS" ] || keytool -genkeypair -keystore "$KS" -storepass "$PW" -keypass "$PW" -alias bitti -keyalg RSA -keysize 2048 -validity 10000 -dname "CN=BITTI debug" 2>/dev/null
apksigner sign --ks "$KS" --ks-pass env:PW --key-pass env:PW --out $OUT/BITTI.apk aligned.apk
apksigner verify --verbose $OUT/BITTI.apk | head -6
ls -l $OUT/BITTI.apk
