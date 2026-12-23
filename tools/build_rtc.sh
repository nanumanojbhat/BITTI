#!/bin/bash
# SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
# SPDX-FileCopyrightText: 2026 Manoj Bhat
# Static Mbed TLS + libdatachannel (WebRTC data channels, WebSocket) for BITTI: tools/build_rtc.sh linux|windows|android <out-dir>
# Result: <out>/include and <out>/lib. Pass <out> as RTC_DIR to the build scripts.
set -euo pipefail
T=${1:?linux|windows|android}; O=$(mkdir -p "${2:?out dir}" && cd "$2" && pwd); S=${RTC_SRC:-$O/src}; mkdir -p "$S"
LDC=a782fe7d2863baa2c1221801e61476c6c2e4f6cf
[ -d "$S/mbed-3.6.8" ] || git clone -q --depth 1 --branch mbedtls-3.6.8 --recurse-submodules --shallow-submodules https://github.com/Mbed-TLS/mbedtls.git "$S/mbed-3.6.8"
if [ ! -d "$S/libdatachannel" ]; then git clone -q --filter=blob:none https://github.com/paullouisageneau/libdatachannel.git "$S/libdatachannel"; git -C "$S/libdatachannel" checkout -q $LDC; git -C "$S/libdatachannel" submodule update -q --init --depth 1 deps/plog deps/usrsctp deps/libjuice deps/json; fi
X=(-G Ninja -DCMAKE_BUILD_TYPE=MinSizeRel -DCMAKE_POSITION_INDEPENDENT_CODE=ON -DCMAKE_POLICY_VERSION_MINIMUM=3.5 )
case $T in
  linux) ;;
  windows) printf "#ifndef min\n#define min(a,b) (((a)<(b))?(a):(b))\n#define max(a,b) (((a)>(b))?(a):(b))\n#endif\n" > "$O/minmax.h"; CO="-include $O/minmax.h"   # usrsctp expects the windows.h macros
    X+=(-DCMAKE_SYSTEM_NAME=Windows -DCMAKE_C_COMPILER=x86_64-w64-mingw32-gcc -DCMAKE_CXX_COMPILER=x86_64-w64-mingw32-g++ -DCMAKE_RC_COMPILER=x86_64-w64-mingw32-windres) ;;
  android) CF="-DNO_IFADDRS"; X+=(-DCMAKE_SYSTEM_NAME=Linux -DCMAKE_SYSTEM_PROCESSOR=aarch64 -DCMAKE_C_COMPILER=aarch64-linux-gnu-gcc -DCMAKE_CXX_COMPILER=aarch64-linux-gnu-g++) ;;
  *) echo "linux, windows or android"; exit 1;;
esac
# sessions run on several threads (PSA keys are shared), so Mbed TLS gets its locks; the data channel code expects the DTLS-SRTP option
C="$O/mbed-src"; rm -rf "$C"; cp -r "$S/mbed-3.6.8" "$C"
for o in MBEDTLS_THREADING_C MBEDTLS_THREADING_PTHREAD MBEDTLS_SSL_DTLS_SRTP; do python3 "$C/scripts/config.py" -f "$C/include/mbedtls/mbedtls_config.h" set $o; done
# WebSocket certificates are checked on Windows too when a CA file is given (upstream skips it there)
sed -i 's/if (std::exchange(verify, false)) {/if (!config.caCertificatePemFile \&\& std::exchange(verify, false)) {/' "$S/libdatachannel/src/impl/websocket.cpp"
X+=("-DCMAKE_C_FLAGS=-ffunction-sections -fdata-sections -w ${CF:-} ${CO:-}" "-DCMAKE_CXX_FLAGS=-ffunction-sections -fdata-sections -w ${CF:-}")
M=(-DENABLE_TESTING=OFF -DENABLE_PROGRAMS=OFF -DMBEDTLS_FATAL_WARNINGS=OFF -DCMAKE_INSTALL_PREFIX="$O")
cmake -S "$C" -B "$O/b-mbed" "${X[@]}" "${M[@]}" >/dev/null; cmake --build "$O/b-mbed" >/dev/null; cmake --install "$O/b-mbed" >/dev/null
cmake -S "$S/libdatachannel" -B "$O/b-ldc" "${X[@]}" -DBUILD_SHARED_LIBS=OFF -DUSE_MBEDTLS=ON -DNO_MEDIA=ON -DNO_EXAMPLES=ON -DNO_TESTS=ON -DCMAKE_PREFIX_PATH="$O" -DCMAKE_FIND_ROOT_PATH="$O" \
  -DMbedTLS_INCLUDE_DIR="$O/include" -DMbedTLS_LIBRARY="$O/lib/libmbedtls.a" -DMbedCrypto_LIBRARY="$O/lib/libmbedcrypto.a" -DMbedX509_LIBRARY="$O/lib/libmbedx509.a" >/dev/null
cmake --build "$O/b-ldc" 2>&1 | grep -E "error|FAILED" | head -20 || true; [ -n "$(find "$O/b-ldc" -name "libdatachannel*.a")" ] || { echo "libdatachannel did not build"; exit 1; }
cp -r "$S/libdatachannel/include/rtc" "$O/include/"; for l in $(find "$O/b-ldc" -name 'libdatachannel*.a' -o -name 'libjuice*.a' -o -name 'libusrsctp*.a'); do cp "$l" "$O/lib/"; done
ls -la "$O/lib"
