<p align="center"><a href="https://nanumanojbhat.github.io/BITTI/"><img src="docs/img/card.png" width="860" alt="BITTI. Will it ever finish? The torrent client that answers."></a></p>

<p align="center">
<a href="https://github.com/nanumanojbhat/BITTI/releases/latest"><img src="https://img.shields.io/github/v/release/nanumanojbhat/BITTI?color=5b7cfa&label=release" alt="Latest release"></a>
<img src="https://img.shields.io/badge/Windows-10%20%7C%2011-5b7cfa" alt="Windows 10 and 11">
<img src="https://img.shields.io/badge/Android-8%2B-4ade80" alt="Android 8 and newer">
<img src="https://img.shields.io/badge/licence-pick%201%20of%2010-ffb547" alt="Pick one of ten licences">
</p>

<p align="center"><b><a href="https://github.com/nanumanojbhat/BITTI/releases/download/v2.0.0/BITTI-Setup-2.0.0.exe">Windows setup</a></b> · <b><a href="https://github.com/nanumanojbhat/BITTI/releases/download/v2.0.0/BITTI-2.0.0.apk">Android APK</a></b> · <a href="https://nanumanojbhat.github.io/BITTI/">Project page</a> · <a href="docs/INSTALL.md">Install guide</a></p>

BITTI is a BitTorrent client for Windows and Android on one C++ engine written for it. It tells you whether a download can finish, why it is not faster, and what you can do about it.

![BITTI on Windows, demo data](docs/img/windows.png)

## What it does that we did not find in other clients

| | |
|---|---|
| **Can it finish?** | Every torrent and file shows which pieces no connected peer has, and how far the connected ones can take you. |
| **Why not faster?** | One measurement a second, and a sentence: your limit, your disk, no peers, no slot, or their upload speed. |
| **Piece parcels** | Get only the missing pieces from a friend as a small file. Each piece is checked before use. |
| **Swarm diary** | Learns the hours when a full copy is online. Says nothing until it has three days of data. |
| **Last copy warning** | Tells you before you remove the only full copy anyone has seen. |
| **Fake file stop** | A "film" that is really a program is paused. |

We compared source code and public pages of eight clients on 23 December 2026. That is a search, not a proof. If you know one that has these, open an issue.

## On Android

<p><img src="docs/img/phone-list.webp" width="24%" alt="List of torrents"> <img src="docs/img/phone-blocked.webp" width="24%" alt="A download that cannot finish yet"> <img src="docs/img/phone-ok.webp" width="24%" alt="A download that can finish"> <img src="docs/img/phone-light.webp" width="24%" alt="Light theme"></p>

## Also inside
uTP and TCP, DHT for IPv4 and IPv6, PEX, local discovery, encryption, hole punching, web seeds, magnet links, v2 torrents, streaming while downloading, RSS with rules, about 3,100 public trackers ([how they are used](docs/TRACKERS.md)), drive and disk-space guards, schedules, JSON-RPC, a Chrome extension, updates inside the app.

## Install
**Windows**, in PowerShell:
```powershell
iwr https://github.com/nanumanojbhat/BITTI/releases/download/v2.0.0/BITTI-Setup-2.0.0.exe -OutFile $env:TEMP\bitti.exe
Get-FileHash $env:TEMP\bitti.exe          # compare with SHA256SUMS.txt in the release
& $env:TEMP\bitti.exe /S /firewall /launch
```
Or run the setup and click. Windows may say the publisher is unknown, because the certificate is our own.

**Android:** open the APK on the phone, or `adb install BITTI-2.0.0.apk`. All steps: [docs/INSTALL.md](docs/INSTALL.md). Signatures: [docs/SIGNING.md](docs/SIGNING.md).

## What is tested
- 32 checks with real transfers between several engines on one PC, 26 unit checks, 19 checks on the exact Android engine under emulation, 10 checks of the Android screens.
- One seed to one downloader: 111 MiB/s with hashing and disk writes, both sides sharing two CPU cores. This says nothing about your line or swarm.
- The Windows app and setup were run under Wine for this release. IPv6 on the wire and router port changes were not tested.

## Limits
No iPhone app. No WebTorrent peers. Hybrid torrents join the v1 swarm only. The Android VPN hold pauses transfers; it is not a firewall. BITTI has no telemetry, but it does contact GitHub for updates and tracker lists, and public DNS on Android when the phone's own DNS fails.

## Build
```bash
sh windows/build.sh                                                        # mingw-w64
sh packaging/windows-installer/build.sh "$PWD/windows/BITTI.exe" 2.0.0
MBED_DIR=... sh android/build_daemon.sh && ANDROID_JAR=... BUILD_TOOLS=... bash android/app/build.sh
```
Test: `MBED_DIR=... bash tests/engine/build_native.sh && build/linux/unit && python3 tests/engine/test_swarm.py build/linux/bittid`

`engine/` shared C++ · `windows/` Direct2D app · `android/` Java app without Gradle · `packaging/` setup and PowerShell · `tests/` · `docs/` page, [RPC API](docs/RPC_API.md), notes

## Licence
Pick any one of ten: MIT, Apache-2.0, BSD-3-Clause, MPL-2.0, GPL-3.0-or-later, LGPL-3.0-or-later, AGPL-3.0-or-later, Unlicense, 0BSD, CC0-1.0. See [LICENSE](LICENSE). Other people's parts: [THIRD-PARTY.md](THIRD-PARTY.md).

Use BITTI for files you have the right to share.

**Crafted by Manoj Bhat**
