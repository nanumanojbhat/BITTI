#!/bin/sh
# SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
# SPDX-FileCopyrightText: 2026 Manoj Bhat
set -e
cd "$(dirname "$0")"
x86_64-w64-mingw32-windres app.rc -O coff -o app.res
FLAGS="-municode -mwindows -O2 -DNDEBUG -Wall -Wno-misleading-indentation -Wno-unused-function -std=gnu++17 -static -static-libgcc -static-libstdc++"
RTCF=""; RTCL=""; if [ -n "$RTC_DIR" ]; then L=$RTC_DIR/lib; RTCF="-DBITTI_RTC -DRTC_STATIC -I$RTC_DIR/include"; RTCL="$L/libdatachannel.a $L/libjuice.a $L/libusrsctp.a $L/libmbedtls.a $L/libmbedx509.a $L/libmbedcrypto.a -lwinpthread -lbcrypt"; else echo "RTC_DIR is not set: building without browser (WebTorrent) peers, see tools/build_rtc.sh"; fi
x86_64-w64-mingw32-g++ $FLAGS $RTCF -ffunction-sections -fdata-sections -Wl,--gc-sections -I. -I../engine gui_main.cpp gui_modals.cpp gui_draw.cpp gui_rss.cpp gui_extras.cpp gui_lifecycle.cpp gui_update.cpp ../engine/engine_core.cpp ../engine/engine_net.cpp ../engine/engine_dht.cpp ../engine/engine_mse.cpp ../engine/engine_disk.cpp ../engine/engine_extra.cpp ../engine/engine_utp.cpp ../engine/engine_track.cpp ../engine/engine_priv.cpp ../engine/engine_v2.cpp ../engine/engine_auto.cpp ../engine/engine_flow.cpp ../engine/engine_tools.cpp ../engine/engine_rpc.cpp ../engine/engine_irc.cpp ../engine/engine_insight.cpp ../engine/engine_rtc.cpp app.res -o BITTI.exe $RTCL \
  -ld2d1 -ldwrite -lgdi32 -lshell32 -lole32 -loleaut32 -lcomctl32 -lcomdlg32 -luuid -lws2_32 -lwinhttp -luxtheme -ladvapi32 -liphlpapi -lsecur32 -lcrypt32
x86_64-w64-mingw32-strip BITTI.exe
ls -la BITTI.exe
