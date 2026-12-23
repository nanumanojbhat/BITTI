#!/bin/bash
# SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
# SPDX-FileCopyrightText: 2026 Manoj Bhat
# Build the engine daemon for this PC -> build/linux/bittid (needs a native mbedTLS 3.6 build in $MBED_DIR)
# With RTC_DIR (tools/build_rtc.sh linux <dir>) the build includes WebTorrent and MBED_DIR is not needed.
set -e
R="$(cd "$(dirname "$0")/../.." && pwd)"; cd $R; M=${MBED_DIR:-$RTC_DIR}; [ -n "$M" ] || { echo "set RTC_DIR or MBED_DIR"; exit 1; }; O=build/linux; mkdir -p $O/obj
L=$M/library; X=""; RF=""; if [ -n "$RTC_DIR" ]; then M=$RTC_DIR; L=$M/lib; X="$L/libdatachannel.a $L/libjuice.a $L/libusrsctp.a"; RF="-DBITTI_RTC -DRTC_STATIC"; fi
F="-O1 -std=c++17 -w -DBITTI_MBEDTLS -DBITTI_ANDROID $SAN -Iengine -I$M/include $RF -include engine/dnsshim.h -pthread"
NEW=$(ls -t engine/*.h engine/*.inc | head -1)
ls engine/android_main.cpp engine/android_net.cpp engine/engine_*.cpp | xargs -P2 -I{} sh -c "o=$O/obj/\$(basename {} .cpp).o; if [ ! -f \$o ] || [ {} -nt \$o ] || [ $NEW -nt \$o ]; then g++ $F -c {} -o \$o || echo FAILED {}; fi"
LINK=-static; [ -n "$SAN" ] && LINK="$SAN"
g++ $LINK -pthread $O/obj/*.o $X $L/libmbedtls.a $L/libmbedx509.a $L/libmbedcrypto.a -o $O/bittid 2>&1 | grep -E "error|undefined" || true
if [ -f tests/engine/unit.cpp ]; then g++ $F tests/engine/unit.cpp $(ls $O/obj/*.o | grep -v android_main) $X $L/libmbedtls.a $L/libmbedx509.a $L/libmbedcrypto.a $LINK -pthread -o $O/unit 2>&1 | grep -E "error|undefined" || true; fi
ls -la $O/bittid
