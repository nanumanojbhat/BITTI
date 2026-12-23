# Signatures and how to check them

Every release file carries several independent signatures. Use whichever tool you have.

| What | Signature | Check with |
|---|---|---|
| `BITTI-<v>.apk` | Android APK signature v1, v2, v3 and v4 (`.idsig`) from the BITTI release key | `apksigner verify --print-certs BITTI-<v>.apk` |
| `BITTI-Setup-<v>.exe` and the `BITTI.exe` it installs | Windows Authenticode, SHA-256, RFC 3161 timestamp (self-issued certificate, see below) | PowerShell `Get-AuthenticodeSignature`, or `osslsigncode verify` |
| `SHA256SUMS.txt` | OpenSSH ed25519 signature (`.sig`) and OpenPGP signature (`.asc`) | `ssh-keygen -Y verify`, `gpg --verify` |
| every release file | OpenSSH signature next to it (`<file>.sig`) | `ssh-keygen -Y verify` |
| files built by CI | GitHub build provenance attestation (Sigstore, SLSA) | `gh attestation verify <file> -R nanumanojbhat/BITTI` |

Public keys are in `keys/`: `bitti-release-ed25519.pub`, `bitti-release-gpg.asc`, `bitti-codesign.crt`, `bitti-apk-signing-cert.pem`. Compare fingerprints with the ones printed on the release page.

## Verify (PowerShell)
```powershell
cd $env:USERPROFILE\Downloads
Get-FileHash .\BITTI-Setup-2.0.0.exe -Algorithm SHA256        # compare with SHA256SUMS.txt
Get-AuthenticodeSignature .\BITTI-Setup-2.0.0.exe | Format-List Status,SignerCertificate,TimeStamperCertificate
# OpenSSH (Windows 10/11 ships ssh-keygen)
ssh-keygen -Y verify -f allowed_signers -I bitti-release -n file -s SHA256SUMS.txt.sig < SHA256SUMS.txt
# GnuPG (Gpg4win): gpg --import bitti-release-gpg.asc ; gpg --verify SHA256SUMS.txt.asc SHA256SUMS.txt
```
## Verify (Android, from a PC)
```powershell
& "$env:LOCALAPPDATA\Android\Sdk\build-tools\35.0.0\apksigner.bat" verify --verbose --print-certs BITTI-2.0.0.apk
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
For warning-free installs on other people's PCs, one of these is needed:
1. **SignPath Foundation**: free code signing for qualifying open-source projects (OSI licence, public repo with automated builds, MFA, earlier releases, project reputation). Apply at https://signpath.org. Applications can be declined for projects that are too new.
2. **Azure Artifact Signing** (formerly Trusted Signing): Microsoft's managed service, about USD 10 a month, identity validation required.
3. A paid OV/EV certificate from a CA.
Sources: https://learn.microsoft.com/windows/apps/package-and-deploy/code-signing-options

## Making a release
```bash
KEYS=/secure/keys VERSION=2.0.0 BUILD_TOOLS=/path/to/build-tools tools/sign-release.sh
```
The private keys (`bitti-release.p12` + `release.pass`, `bitti-codesign.key`, `bitti-release-ed25519`, the GPG secret key) are never committed. Keep an offline copy: losing the APK key means users must uninstall before they can install a build signed with a new key.
