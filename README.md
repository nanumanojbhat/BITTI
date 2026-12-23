<p align="center"><a href="https://nanumanojbhat.github.io/BITTI/"><img src="docs/img/card.png" width="860" alt="BITTI. 99% is the loneliest number."></a></p>

<p align="center">
<a href="https://github.com/nanumanojbhat/BITTI/releases"><img src="https://img.shields.io/endpoint?url=https%3A%2F%2Fraw.githubusercontent.com%2Fnanumanojbhat%2FBITTI%2Fstats%2Fdownloads.json&style=for-the-badge" alt="Total downloads"></a>
<a href="https://github.com/nanumanojbhat/BITTI/releases/latest"><img src="https://img.shields.io/github/v/release/nanumanojbhat/BITTI?color=5b7cfa&label=release&style=for-the-badge" alt="Latest release"></a>
<a href="https://github.com/nanumanojbhat/BITTI/actions/workflows/ci.yml"><img src="https://img.shields.io/github/actions/workflow/status/nanumanojbhat/BITTI/ci.yml?branch=main&label=tests&style=for-the-badge" alt="Tests"></a>
<img src="https://img.shields.io/badge/licence-pick%201%20of%2010-ffb547?style=for-the-badge" alt="Pick one of ten licences">
</p>

<h3 align="center"><a href="https://github.com/nanumanojbhat/BITTI/releases/latest">Get it for Windows or Android</a> &nbsp;·&nbsp; <a href="https://nanumanojbhat.github.io/BITTI/">Play with it in your browser</a></h3>

Somebody out there has your last piece. **BITTI** is the torrent client that tells you if they are online, why it is slow, and how to finish anyway. In words. Like a friend who knows torrents and has no patience for progress bars.

![BITTI on Windows](docs/img/windows.png)

## Six things we went looking for elsewhere and couldn't find

| | |
|---|---|
| **Can it finish?** | "Yes", or "no, and these 20 pieces are why". For the torrent and for every file. |
| **Why not faster?** | Five minutes of evidence, one guilty party, one sentence. If your PC is innocent it says so, and you can stop restarting the router. |
| **Piece parcels** | Stuck at 97%? Text a friend. They send back a small file with only your missing pieces. By mail, USB stick or pigeon. |
| **Swarm diary** | Learns when the full copy usually comes online. "Try between 19:00 and 23:00." |
| **Last copy warning** | About to delete the only full copy anyone has seen? A tap on the shoulder. |
| **Fake file stop** | A "film" that starts with `MZ` is a Windows program in a fake moustache. Paused. |

We searched eight clients on 23 December 2026: source code where it exists, public pages where it does not. We could have missed one. Prove it in an issue and we will fix this table with a red face.

## The whole engine fits in your pocket

<p><img src="docs/img/phone-list.webp" width="24%" alt="List of torrents"> <img src="docs/img/phone-blocked.webp" width="24%" alt="A download that cannot finish yet"> <img src="docs/img/phone-ok.webp" width="24%" alt="A download that can finish"> <img src="docs/img/phone-light.webp" width="24%" alt="Light theme"></p>

Same C++ engine on the phone and the PC, same blunt answers. Pull the SD card mid-download and it waits politely for you to put it back.

## Under the bonnet

| Finds people | Moves data | Keeps it honest | Makes life easy |
|---|---|---|---|
| DHT over IPv4 and IPv6 | uTP that backs off for your video call | v1 and v2 hashing | Play before it is done |
| [About 3,100 trackers](docs/TRACKERS.md) | TCP, encryption, hole punching | Blames the peer who sent the broken block | Waits for unplugged drives |
| Peer exchange, local discovery | UPnP and NAT-PMP | SOCKS5 and HTTP proxy, IP filter | Stops before the disk is full |
| RSS rules, IRC announces | Web seeds, rarest first, endgame | VPN kill switch on Windows | Unpacks, renames, tidies up |
| Remembers good peers | Cross-seed without a second copy | Four kinds of signature | [JSON-RPC](docs/RPC_API.md) for your doorbell |

## Install

**Windows**, for people who like typing:
```powershell
iwr https://github.com/nanumanojbhat/BITTI/releases/download/v2.0.0/BITTI-Setup-2.0.0.exe -OutFile $env:TEMP\bitti.exe
Get-FileHash $env:TEMP\bitti.exe          # compare with SHA256SUMS.txt in the release
& $env:TEMP\bitti.exe /S /firewall /launch
```
For people who like clicking: run the setup and watch 81 pieces fly together. Windows will ask who we are, because our certificate is home-made. More info, then Run anyway.

**Android:** open the APK on the phone. Four permissions, once, on one screen.

Every step: [INSTALL.md](docs/INSTALL.md). Trust nobody, us included: [SIGNING.md](docs/SIGNING.md).

## Numbers we can look in the eye
- **111 MiB/s**, one seed to one downloader, hashed and written, with one two-core machine playing both roles. Your speed belongs to your line and your swarm.
- **32 of 32** checks with real engines trading real files, 26 of 26 unit checks, 19 of 19 on the exact Android engine under emulation, 10 of 10 Android screens.
- **0** ads, accounts and telemetry.

World's fastest? We will not say that, because nobody can.

## The bad news, before you find it yourself
- No iPhone app. If someone offers you one, run.
- Browser (WebTorrent) peers can't join yet. Hybrid torrents join the v1 swarm only.
- This release was tested under Wine and emulation. IPv6 on a real network and router port changes were not tested.
- The Android VPN hold pauses transfers. It is a brake, not a firewall.
- BITTI asks GitHub for updates and tracker lists, and on Android public DNS when the phone's own fails. None of it is about you.

## Build it yourself
```bash
sh windows/build.sh                                                        # mingw-w64
sh packaging/windows-installer/build.sh "$PWD/windows/BITTI.exe" 2.0.0
MBED_DIR=... sh android/build_daemon.sh && ANDROID_JAR=... BUILD_TOOLS=... bash android/app/build.sh
MBED_DIR=... bash tests/engine/build_native.sh && build/linux/unit && python3 tests/engine/test_swarm.py build/linux/bittid
```
`engine/` the brain · `windows/` Direct2D face · `android/` Java, no Gradle · `packaging/` the show-off installer · `tests/` the bullies · `docs/` the page

## Licence
Ten of them. Pick one: MIT, Apache-2.0, BSD-3-Clause, MPL-2.0, GPL-3.0-or-later, LGPL-3.0-or-later, AGPL-3.0-or-later, Unlicense, 0BSD, CC0-1.0. [LICENSE](LICENSE) · [other people's parts](THIRD-PARTY.md)

Share files you have the right to share.

<p align="center"><b>Crafted by Manoj Bhat</b></p>
