#!/bin/sh
# SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
# SPDX-FileCopyrightText: 2026 Manoj Bhat
# Build BITTI-Setup.exe around a BITTI.exe payload.
#   ./build.sh <path/to/BITTI.exe> [version]      version defaults to 1.0.0 (must be a.b.c or a.b.c.d)
set -e
cd "$(dirname "$0")"
PAYLOAD="${1:?usage: build.sh <path/to/BITTI.exe> [version]}"
VER="${2:-1.0.0}"
case "$VER" in *[!0-9.]*|'') echo "bad version: $VER" >&2; exit 1;; esac
[ -f "$PAYLOAD" ] || { echo "payload not found: $PAYLOAD" >&2; exit 1; }
head -c2 "$PAYLOAD" | grep -q MZ || { echo "payload is not a PE file: $PAYLOAD" >&2; exit 1; }
mkdir -p build
cp "$PAYLOAD" build/payload.bin   # stored as it is, not packed: antivirus programs are suspicious of what they cannot read
set -- $(python3 -c 'import sys, zlib; d = open(sys.argv[1], "rb").read(); print(len(d), "0x%08xu" % zlib.crc32(d))' build/payload.bin); PSIZE=$1; PCRC=$2

V4=$(echo "$VER.0.0.0" | cut -d. -f1-4); VC=$(echo "$V4" | tr . ,)
cat > build/setup.rc <<RC
#include <windows.h>
1 ICON "../bitti.ico"
1 24 "../setup.manifest"
100 RCDATA "payload.bin"
VS_VERSION_INFO VERSIONINFO
FILEVERSION $VC
PRODUCTVERSION $VC
FILEOS VOS_NT_WINDOWS32
FILETYPE VFT_APP
BEGIN
  BLOCK "StringFileInfo"
  BEGIN
    BLOCK "040904b0"
    BEGIN
      VALUE "CompanyName",      "Manoj Bhat"
      VALUE "FileDescription",  "BITTI Setup"
      VALUE "FileVersion",      "$V4"
      VALUE "InternalName",     "BITTI-Setup"
      VALUE "LegalCopyright",   "\251 2026 Manoj Bhat"
      VALUE "ProductName",      "BITTI"
      VALUE "ProductVersion",   "$VER"
      VALUE "OriginalFilename", "BITTI-Setup.exe"
      VALUE "Comments",         "Crafted by Manoj Bhat. https://nanumanojbhat.github.io/BITTI/"
    END
  END
  BLOCK "VarFileInfo"
  BEGIN
    VALUE "Translation", 0x409, 1200
  END
END
RC
(cd build && x86_64-w64-mingw32-windres setup.rc -O coff -o setup.res)
FLAGS="-municode -mwindows -O2 -DNDEBUG -Wall -Wno-misleading-indentation -std=gnu++17 -static -static-libgcc -static-libstdc++"
x86_64-w64-mingw32-g++ $FLAGS -DBITTI_VER=$VER -DPAYLOAD_SIZE=$PSIZE -DPAYLOAD_CRC=$PCRC setup.cpp build/setup.res -o BITTI-Setup.exe \
  -ld2d1 -ldwrite -lole32 -luuid -lshell32 -ladvapi32 -luser32 -lgdi32
x86_64-w64-mingw32-strip BITTI-Setup.exe
echo "imports:"; x86_64-w64-mingw32-objdump -p BITTI-Setup.exe | grep "DLL Name"
ls -la BITTI-Setup.exe
