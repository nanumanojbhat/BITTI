#!/bin/bash
# SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
# SPDX-FileCopyrightText: 2026 Manoj Bhat
# Cross-compile the engine daemon for Android arm64 (static glibc) -> build/android/libbitti.so
# Needs: aarch64-linux-gnu-g++, a static mbedTLS build ($MBED_DIR/include + build/android/libmbed.a)
set -e
R="$(cd "$(dirname "$0")/.." && pwd)"; B=$R/engine; O=$R/build/android; M=${RTC_DIR:-${MBED_DIR:?set RTC_DIR (tools/build_rtc.sh android <dir>) or MBED_DIR}}; X=$O/libmbed.a; RF=""
if [ -n "$RTC_DIR" ]; then L=$RTC_DIR/lib; X="$L/libdatachannel.a $L/libjuice.a $L/libusrsctp.a $L/libmbedtls.a $L/libmbedx509.a $L/libmbedcrypto.a -Wl,--wrap=getaddrinfo,--wrap=freeaddrinfo"; RF="-DBITTI_RTC -DRTC_STATIC"; fi
CXX=aarch64-linux-gnu-g++
FLAGS="-O2 -std=c++17 -w -DBITTI_MBEDTLS -DBITTI_ANDROID $RF -I$B -I$M/include -include $B/dnsshim.h -pthread -ffunction-sections -fdata-sections"
mkdir -p $O/obj
SRCS="$B/android_main.cpp $B/android_net.cpp $(ls $B/engine_*.cpp)"
printf '%s\n' $SRCS | xargs -P2 -I{} sh -c "f={}; o=$O/obj/\$(basename \$f .cpp).o; if [ ! -f \$o ] || [ \$f -nt \$o ] || [ $B/engine.h -nt \$o ] || [ $B/internal.h -nt \$o ] || [ $B/util.h -nt \$o ] || [ $B/winshim.h -nt \$o ]; then echo CC \$f; $CXX $FLAGS -c \$f -o \$o; fi"
$CXX -static -pthread -Wl,--gc-sections $O/obj/*.o $X -o $O/libbitti.so
aarch64-linux-gnu-strip $O/libbitti.so
ls -l $O/libbitti.so
python3 $R/android/patch_syscalls.py $O/libbitti.so
