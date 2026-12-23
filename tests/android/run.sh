#!/bin/bash
# SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
# SPDX-FileCopyrightText: 2026 Manoj Bhat
# Android UI tests on the PC (Robolectric 4.16). Needs ROBO_CP (classpath file), ANDROID_JAR, BITTI_RPC_PORT, BITTI_RPC_KEY and a finished android/app/build.sh
set -e
R="$(cd "$(dirname "$0")/../.." && pwd)"; O=$(mktemp -d); mkdir -p $O/c/com/android/tools; CP=""
for j in $(tr ':' ' ' < "$ROBO_CP"); do case $j in *.aar) n=$O/$(basename "$j" .aar).jar; unzip -p "$j" classes.jar > "$n"; j=$n;; esac; CP=$CP:$j; done; CP=${CP#:}   # Android libraries keep their classes in a jar inside
javac -nowarn -Xlint:none -cp "$ANDROID_JAR:$CP" -d $O/c $(find $R/build/android/apk/gen -name R.java) $R/android/app/src/com/manojbhat/bitti/*.java $R/tests/android/com/manojbhat/bitti/*.java 2>&1 | grep -v "^Note\|^Picked" || true
printf 'android_merged_manifest=%s\nandroid_resource_apk=%s\nandroid_custom_package=com.manojbhat.bitti\n' $R/android/app/AndroidManifest.xml $R/build/android/apk/base.apk > $O/c/com/android/tools/test_config.properties
java -Xmx3g $JOPT -cp "$O/c:$CP:$ANDROID_JAR" org.junit.runner.JUnitCore ${1:-com.manojbhat.bitti.ScreensTest}
