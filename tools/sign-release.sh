#!/bin/bash
# SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
# SPDX-FileCopyrightText: 2026 Manoj Bhat
# Sign every release artifact and write dist/. Keys are read from $KEYS (never stored in the repo):
#   bitti-release.p12 + release.pass   Android APK (v1+v2+v3+v4 signatures)
#   bitti-codesign.key + .crt          Windows Authenticode (osslsigncode, SHA-256, RFC 3161 timestamp when reachable)
#   bitti-release-ed25519(.pub)        OpenSSH signature (ssh-keygen -Y) over SHA256SUMS.txt
#   GPG key "BITTI release" in the local keyring, if present   detached OpenPGP signature over SHA256SUMS.txt
# ANDROID_ONLY=1 leaves Windows out: its entry in update.json stays empty, which every installed Windows version reads as "you have the latest version".
# Usage: KEYS=/path/to/keys VERSION=1.2.0 BUILD_TOOLS=... tools/sign-release.sh
set -euo pipefail
R="$(cd "$(dirname "$0")/.." && pwd)"; KEYS=${KEYS:?set KEYS}; VERSION=${VERSION:?set VERSION}; BT=${BUILD_TOOLS:?set BUILD_TOOLS}
D=$R/dist; rm -rf "$D"; mkdir -p "$D"
TS=${TIMESTAMP_URL:-http://timestamp.digicert.com}
winsign() { # in out
  rm -f "$2"
  if osslsigncode sign -certs "$KEYS/bitti-codesign.crt" -key "$KEYS/bitti-codesign.key" -h sha256 -n "BITTI" -i "https://github.com/nanumanojbhat/BITTI" -ts "$TS" -in "$1" -out "$2" 2>/dev/null; then echo "signed (timestamped) $2"
  else osslsigncode sign -certs "$KEYS/bitti-codesign.crt" -key "$KEYS/bitti-codesign.key" -h sha256 -n "BITTI" -i "https://github.com/nanumanojbhat/BITTI" -in "$1" -out "$2" >/dev/null && echo "signed (no timestamp server reachable) $2"; fi
}
# Windows: sign the app, build the installer around the signed app, sign the installer
EXE="BITTI-Setup-$VERSION.exe"; [ -z "${ANDROID_ONLY:-}" ] || EXE=""
if [ -n "$EXE" ]; then
winsign "$R/windows/BITTI.exe" "$R/build/BITTI-signed.exe"
(cd "$R/packaging/windows-installer" && sh build.sh "$R/build/BITTI-signed.exe" "$VERSION" >/dev/null)
winsign "$R/packaging/windows-installer/BITTI-Setup.exe" "$D/$EXE"
fi
# Android: v1+v2+v3+v4
APK_IN=$R/build/android/apk/aligned.apk
[ -f "$APK_IN" ] || { echo "run android/app/build.sh first"; exit 1; }
export PW="$(cat "$KEYS/release.pass")"
"$BT/apksigner" sign --ks "$KEYS/bitti-release.p12" --ks-key-alias bitti --ks-pass env:PW --key-pass env:PW \
  --v1-signing-enabled true --v2-signing-enabled true --v3-signing-enabled true --v4-signing-enabled true \
  --out "$D/BITTI-$VERSION.apk" "$APK_IN"
"$BT/apksigner" verify --verbose --print-certs "$D/BITTI-$VERSION.apk" | head -12
cp "$R/chrome-extension.zip" "$D/" 2>/dev/null || (cd "$R" && zip -qr "$D/chrome-extension.zip" chrome-extension)
# checksums + signatures
cp "$R/keys/bitti-release-gpg.asc" "$R/keys/bitti-codesign.crt" "$D/"
(cd "$D" && python3 "$R/tools/make_update_manifest.py" "$VERSION" "https://github.com/nanumanojbhat/BITTI/releases/download/v$VERSION" "${EXE:--}" "BITTI-$VERSION.apk" "${NOTES:-}" >/dev/null)
(cd "$D" && python3 "$R/tools/make_sbom.py" "$VERSION" $EXE "BITTI-$VERSION.apk" > sbom.spdx.json)
(cd "$D" && sha256sum $EXE BITTI-$VERSION.apk chrome-extension.zip update.json sbom.spdx.json > SHA256SUMS.txt)
ssh-keygen -Y sign -f "$KEYS/bitti-release-ed25519" -n file "$D/SHA256SUMS.txt" >/dev/null && echo "ssh signature written"
for f in BITTI-$VERSION.apk $EXE; do ssh-keygen -Y sign -f "$KEYS/bitti-release-ed25519" -n file "$D/$f" >/dev/null; done
if gpg --list-secret-keys "BITTI release" >/dev/null 2>&1; then gpg --batch --yes --armor --detach-sign -u "BITTI release" "$D/SHA256SUMS.txt" && echo "gpg signature written"; fi
echo "allowed-signers:"; printf 'bitti-release %s\n' "$(cut -d' ' -f1-2 "$KEYS/bitti-release-ed25519.pub")" | tee "$D/allowed_signers"
ls -l "$D"
