# Signatures and how to check them

Every release file carries several independent signatures. Use whichever tool you have.

| What | Signature | Check with |
|---|---|---|
| `BITTI-<v>.apk` | Android APK signature v1, v2, v3 and v4 (`.idsig`) from the BITTI release key | `apksigner verify --print-certs BITTI-<v>.apk` |
| `BITTI-Setup-<v>.exe` and the `BITTI.exe` it installs | Windows Authenticode, SHA-256, RFC 3161 timestamp (self-issued certificate, see below) | PowerShell `Get-AuthenticodeSignature`, or `osslsigncode verify` |
| `SHA256SUMS.txt` | OpenSSH ed25519 signature (`.sig`) and OpenPGP signature (`.asc`) | `ssh-keygen -Y verify`, `gpg --verify` |
| every release file | OpenSSH signature next to it (`<file>.sig`) | `ssh-keygen -Y verify` |
| `BITTI-*.exe`, `*.apk`, `SHA256SUMS.txt` | Sigstore, without any key of ours: `<file>.sigstore.json`, written to a public log | `cosign verify-blob --bundle <file>.sigstore.json --certificate-identity-regexp "^https://github.com/nanumanojbhat/BITTI/" --certificate-oidc-issuer https://token.actions.githubusercontent.com <file>` |
| `BITTI-*.exe`, `*.apk` | GitHub attestation: the repository vouches for these exact files after checking our own signature | `gh attestation verify <file> -R nanumanojbhat/BITTI --predicate-type https://nanumanojbhat.github.io/BITTI/signed-release/v1` |
| what is inside | `sbom.spdx.json`, SPDX 2.3 | any SPDX tool |

Public keys are in `keys/`: `bitti-release-ed25519.pub`, `bitti-release-gpg.asc`, `bitti-codesign.crt`, `bitti-apk-signing-cert.pem`. Compare fingerprints with the ones printed on the release page.

## Verify (PowerShell)
```powershell
cd $env:USERPROFILE\Downloads
Get-FileHash .\BITTI-Setup-2.1.3.exe -Algorithm SHA256        # compare with SHA256SUMS.txt
Get-AuthenticodeSignature .\BITTI-Setup-2.1.3.exe | Format-List Status,SignerCertificate,TimeStamperCertificate
# OpenSSH (Windows 10/11 ships ssh-keygen)
ssh-keygen -Y verify -f allowed_signers -I bitti-release -n file -s SHA256SUMS.txt.sig < SHA256SUMS.txt
# GnuPG (Gpg4win): gpg --import bitti-release-gpg.asc ; gpg --verify SHA256SUMS.txt.asc SHA256SUMS.txt
```
## Verify (Android, from a PC)
```powershell
& "$env:LOCALAPPDATA\Android\Sdk\build-tools\35.0.0\apksigner.bat" verify --verbose --print-certs BITTI-2.1.3.apk
# the certificate SHA-256 must match keys/bitti-apk-signing-cert.pem
```
The same APK key signs every update, so Android refuses an update signed by anyone else.

## Why Windows may still warn
The Authenticode certificate is issued by the project itself. It proves the file was not changed after signing and shows the publisher name, but Windows does not trust it by default, so SmartScreen can still say "unknown publisher". Microsoft only trusts certificates chaining to its root programme; self-signed certificates are not accepted for general distribution.

To trust it on your own PC (once):
```powershell
Import-Certificate -FilePath .\keys\bitti-codesign.crt -CertStoreLocation Cert:\CurrentUser\TrustedPublisher
Import-Certificate -FilePath .\keys\bitti-codesign.crt -CertStoreLocation Cert:\CurrentUser\Root   # confirm the Windows prompt
```
Ways to a warning-free install, checked on 23 December 2026:

| Way | Cost | For this project |
|---|---|---|
| **Microsoft Store (MSIX)** | free, worldwide | Microsoft signs the package itself, so there is no warning. The package is ready: run the *store-package* workflow with the name and publisher from Partner Center. Needs the author's Microsoft developer account and ID check. |
| **SignPath Foundation** | free | For open-source projects that are already released and known. The publisher shown is "SignPath Foundation". Apply at https://signpath.org. New projects can be turned down. |
| **Certum Open Source** | from about EUR 25 to 49 a year | A trusted certificate in the author's own name. Windows can still warn until enough people have installed it. |
| Azure Artifact Signing | about USD 10 a month | Not open to individuals in India: only the US and Canada for people. |
| EV certificate | hundreds a year | No longer skips the warning since 2024. |

Sources: https://learn.microsoft.com/windows/apps/package-and-deploy/code-signing-options, https://signpath.org, https://shop.certum.eu

Android: from 2027 Google plans to ask for developer verification in every country for installs outside the Play Store. Registering the package name and key in the Android Developer Console will then avoid extra steps for users.

## Making a release
```bash
KEYS=/secure/keys VERSION=2.1.3 BUILD_TOOLS=/path/to/build-tools tools/sign-release.sh
```
The private keys (`bitti-release.p12` + `release.pass`, `bitti-codesign.key`, `bitti-release-ed25519`, the GPG secret key) are never committed. Keep an offline copy: losing the APK key means users must uninstall before they can install a build signed with a new key.
