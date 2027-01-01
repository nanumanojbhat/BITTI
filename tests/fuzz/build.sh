#!/bin/bash
# SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
# SPDX-FileCopyrightText: 2026 Manoj Bhat
# Build the two fuzzers -> build/fuzz/peer and build/fuzz/parse (clang with libFuzzer; $MBED_DIR or $RTC_DIR as for tests/engine/build_native.sh)
# Run: build/fuzz/peer -max_total_time=60 -max_len=8192 <folder for the corpus>
set -e
R="$(cd "$(dirname "$0")/../.." && pwd)"; cd "$R"; M=${MBED_DIR:-$RTC_DIR}; [ -n "$M" ] || { echo "set RTC_DIR or MBED_DIR"; exit 1; }; L=$M/library; [ -d "$L" ] || L=$M/lib
O=build/fuzz; mkdir -p $O/obj; S="-fsanitize=address,undefined -fno-sanitize-recover=undefined -g"
F="-O1 -std=c++17 -w -DBITTI_MBEDTLS -DBITTI_ANDROID -Iengine -I$M/include -include engine/dnsshim.h -pthread"
ls engine/android_net.cpp engine/engine_*.cpp | grep -v engine_core | xargs -P"$(nproc)" -I{} sh -c "clang++ $F $S -fsanitize=fuzzer-no-link -c {} -o $O/obj/\$(basename {} .cpp).o"
for k in PEER PARSE; do clang++ $F $S -fsanitize=fuzzer -DFUZZ_$k tests/fuzz/fuzz.cpp $O/obj/*.o $L/libmbedtls.a $L/libmbedx509.a $L/libmbedcrypto.a -o $O/$(echo $k | tr A-Z a-z); done
ls -la $O/peer $O/parse
