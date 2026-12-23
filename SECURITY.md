# Security

**Found a hole? Please tell me in private:** [report a vulnerability](https://github.com/nanumanojbhat/BITTI/security/advisories/new). Only the maintainer can read it. Please do not open a public issue for it.

Say which version and system you use, what you did, what happened, and what you expected. A torrent file, magnet or short script that shows it helps most. BITTI is made by one person, so there is no promised reply time, but security comes before features.

## Which versions get fixes
The newest release. BITTI offers updates by itself; older versions are not patched.

## What counts
- A torrent, magnet, peer, tracker, search source, RSS feed or web page that makes BITTI crash, run code, write outside the download folder or reach your local network
- Anything that gets around the VPN lock, the proxy or Offline mode
- Anything that gets around the update checks or the local remote-control key

Not a hole: the "unknown publisher" notice in Windows (the certificate is our own, see [docs/SIGNING.md](docs/SIGNING.md)), and what other people share in swarms.

## Check what you downloaded
Every release has `SHA256SUMS.txt` and several independent signatures. [docs/SIGNING.md](docs/SIGNING.md) shows how to check each one.

## What runs by itself
Every change is built for Windows and Android and tested, also with memory checks on. CodeQL reads the code weekly. Build tools are pinned to exact versions. The signing keys are not on GitHub, so nobody who gets into this repository can sign a release.
