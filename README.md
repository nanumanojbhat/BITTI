<p align="center"><a href="https://nanumanojbhat.github.io/BITTI/"><img src="docs/img/card.png" width="860" alt="BITTI. 99% is the loneliest number."></a></p>

<p align="center">
<a href="https://github.com/nanumanojbhat/BITTI/releases"><img src="https://img.shields.io/endpoint?url=https%3A%2F%2Fraw.githubusercontent.com%2Fnanumanojbhat%2FBITTI%2Fstats%2Fdownloads.json&style=for-the-badge" alt="Total downloads"></a>
<a href="https://github.com/nanumanojbhat/BITTI/releases/latest"><img src="https://img.shields.io/github/v/release/nanumanojbhat/BITTI?color=5b7cfa&label=release&style=for-the-badge" alt="Latest release"></a>
<a href="https://github.com/nanumanojbhat/BITTI/actions/workflows/ci.yml"><img src="https://img.shields.io/github/actions/workflow/status/nanumanojbhat/BITTI/ci.yml?branch=main&label=tests&style=for-the-badge" alt="Tests"></a>
<a href="https://nanumanojbhat.github.io/BITTI/#get"><img src="https://img.shields.io/endpoint?url=https%3A%2F%2Fraw.githubusercontent.com%2Fnanumanojbhat%2FBITTI%2Fscans%2Fbadge.json&style=for-the-badge" alt="Antivirus engines that flag it"></a>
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
| DHT over IPv4 and IPv6 | **Browser peers over WebRTC (WebTorrent)** | v1 and v2 hashing, both swarms for hybrids | Play before it is done |
| [About 3,100 trackers](docs/TRACKERS.md) | uTP that backs off for your video call, TCP, hole punching | Blames the peer who sent the broken block | Waits for unplugged drives |
| Peer exchange, local discovery | UPnP and NAT-PMP | SOCKS5 and HTTP proxy, IP filter | Stops before the disk is full |
| RSS rules, IRC announces | Web seeds, rarest first, endgame, super seeding | VPN kill switch on Windows, VPN lock on Android | Unpacks, renames, tidies up |
| DHT through a SOCKS5 proxy that relays UDP | Encrypted name lookup when the normal one fails | Encrypted handshake first on a VPN or proxy | |
| Remembers good peers | Cross-seed without a second copy | Six kinds of signature | [JSON-RPC](docs/RPC_API.md) for your doorbell |

## Your browser friends can join now
Some people download inside a web page (WebTorrent). Most desktop clients cannot see them. BITTI can: it takes pieces from browsers, gives pieces to browsers, and stands in the middle as an interpreter, so a browser can finish a file that only old-school peers have.

## Install

**Windows**, for people who like typing:
```powershell
iwr https://github.com/nanumanojbhat/BITTI/releases/download/v2.1.5/BITTI-Setup-2.1.5.exe -OutFile $env:TEMP\bitti.exe
Get-FileHash $env:TEMP\bitti.exe          # compare with SHA256SUMS.txt in the release
& $env:TEMP\bitti.exe /S /firewall /launch
```
For people who like clicking: run the setup and watch 81 pieces fly together. Windows will ask who we are, because our certificate is home-made. More info, then Run anyway.

**Android:** open the APK on the phone. Four permissions, once, on one screen.

Every step: [INSTALL.md](docs/INSTALL.md). Trust nobody, us included: [SIGNING.md](docs/SIGNING.md).

## Numbers we can look in the eye
- **111 MiB/s**, one seed to one downloader, hashed and written, with one two-core machine playing both roles. Your speed belongs to your line and your swarm.
- **37 of 37** checks with real engines trading real files, 4 of 4 with 1,400 people connected at once, 15 of 15 hybrid checks against libtorrent, 7 of 7 against the real WebTorrent client in a real Chromium, 43 of 43 unit checks, 19 of 19 on the exact Android engine under emulation, 14 of 14 Android checks.
- **42 of 42** VPN and proxy checks with every packet counted. We pulled the VPN out mid-download, and stopped the proxy's UDP relay mid-session. Packets on the normal line: 0.
- The same tests run again with every memory access watched. On day one that found a crash on quitting in our own code.
- Every change is installed, run and uninstalled on a **real Windows machine**, firewall rule included.
- **3,639** trackers get a knock on the door every night. 234 answered the first time.
- **0** ads, accounts and telemetry.

World's fastest? We will not say that, because nobody can.

## The bad news, before you find it yourself
- Your antivirus may not like us. Some judge a new program by its looks, and Trend Micro's guessing engine has flagged the setup. Every release goes to about 70 scanners, and the badge at the top shows the answer, good or bad. If yours complains: compare the file with `SHA256SUMS.txt`, report a false alarm, and leave your antivirus on.
- No iPhone app. If someone offers you one, run.
- Not tested yet: a real phone with this version (that includes the new Android VPN lock), IPv6 on a real network, routers that change the port.
- Browser peers need WebRTC, and WebRTC would talk around a proxy, so it is off while you use one.
- The Android VPN lock ties BITTI's connections to your VPN. It guards BITTI, not your phone: for that, use Android's own "Block connections without VPN".
- With a VPN adapter chosen on Windows, name lookups still go through Windows itself.
- BITTI asks GitHub for updates and tracker lists, and public DNS when the normal one fails. None of it is about you. A magnet's file list comes from peers, never from a public cache. Offline mode switches it all off. The full list of connections: [PRIVACY.md](PRIVACY.md).

## Build it yourself
```bash
bash tools/build_rtc.sh windows /tmp/rtc && RTC_DIR=/tmp/rtc sh windows/build.sh   # mingw-w64, ninja
sh packaging/windows-installer/build.sh "$PWD/windows/BITTI.exe" 2.1.8
bash tools/build_rtc.sh android /tmp/rta && RTC_DIR=/tmp/rta bash android/build_daemon.sh && ANDROID_JAR=... BUILD_TOOLS=... bash android/app/build.sh
bash tools/build_rtc.sh linux /tmp/rtl && RTC_DIR=/tmp/rtl bash tests/engine/build_native.sh && build/linux/unit && python3 tests/engine/test_swarm.py build/linux/bittid
```
`engine/` the brain · `windows/` Direct2D face · `android/` Java, no Gradle · `packaging/` the show-off installer · `tests/` the bullies · `docs/` the page

## Licence
Ten of them. Pick one: MIT, Apache-2.0, BSD-3-Clause, MPL-2.0, GPL-3.0-or-later, LGPL-3.0-or-later, AGPL-3.0-or-later, Unlicense, 0BSD, CC0-1.0. [LICENSE](LICENSE) · [other people's parts](THIRD-PARTY.md)

## Legal notice
BITTI is a general-purpose BitTorrent client for lawful file transfer: open-source software, public-domain and Creative Commons works, and data you own.

- **Your responsibility.** Share and download only what you have the right to. You are responsible for following the laws that apply to you, including copyright. The developer does not encourage or condone infringement.
- **No content from us.** BITTI does not host, store, or distribute any files. Its search feature queries third-party public sources directly, and any published tracker lists are provided solely as neutral protocol endpoints without monitoring or endorsing the content in any swarm. The app on your device stores and shares only the torrents you add.
- **Not an antivirus, not a firewall.** Fake file stop compares a file's first bytes with its name. It cannot find every bad file, so scan what you download. Piece parcels prove that data matches the torrent, not that it is safe or legal. The proxy, kill switch, VPN guard and VPN lock are best-effort controls. They are not a firewall and do not guarantee anonymity or stop every operating-system, DNS or IPv6 leak.
- **Estimates.** Swarm diary and last copy warning are guesses from what your own BITTI has seen.
- **No warranty.** BITTI is provided "as is", without warranty of any kind. To the extent the law allows, the author is not liable for any claim, damage or loss from using it. Your chosen [licence](LICENSE) has the full wording.
- **Trademarks.** qBittorrent, BiglyBT, Transmission, Deluge, LibreTorrent, Tixati, Flud, µTorrent, WebTorrent, Windows, Android and other names belong to their owners. Naming them does not imply affiliation or endorsement.

What BITTI connects to, line by line: [PRIVACY.md](PRIVACY.md).


<p align="center"><b>Crafted by Manoj Bhat</b></p>
