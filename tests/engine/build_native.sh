#!/bin/bash
# SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
# SPDX-FileCopyrightText: 2026 Manoj Bhat
# Build the engine daemon for this PC -> build/linux/bittid (needs a native mbedTLS 3.6 build in $MBED_DIR)
set -e
R="$(cd "$(dirname "$0")/../.." && pwd)"; cd $R; M=${MBED_DIR:?set MBED_DIR}; O=build/linux; mkdir -p $O/obj
F="-O1 -std=c++17 -w -DBITTI_MBEDTLS -DBITTI_ANDROID $SAN -Iengine -I$M/include -include engine/dnsshim.h -pthread"
NEW=$(ls -t engine/*.h engine/*.inc | head -1)
ls engine/android_main.cpp engine/android_net.cpp engine/engine_*.cpp | xargs -P2 -I{} sh -c "o=$O/obj/\$(basename {} .cpp).o; if [ ! -f \$o ] || [ {} -nt \$o ] || [ $NEW -nt \$o ]; then g++ $F -c {} -o \$o || echo FAILED {}; fi"
LINK=-static; [ -n "$SAN" ] && LINK="$SAN"
g++ $LINK -pthread $O/obj/*.o $M/library/libmbedtls.a $M/library/libmbedx509.a $M/library/libmbedcrypto.a -o $O/bittid 2>&1 | grep -E "error|undefined" || true
if [ -f tests/engine/unit.cpp ]; then g++ $F tests/engine/unit.cpp $(ls $O/obj/*.o | grep -v android_main) $M/library/libmbedtls.a $M/library/libmbedx509.a $M/library/libmbedcrypto.a $LINK -pthread -o $O/unit 2>&1 | grep -E "error|undefined" || true; fi
ls -la $O/bittid
