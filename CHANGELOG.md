# Changelog

## 2.1.1 (23 December 2026)
- Mbed TLS 3.6.8 (was 3.6.2) with a year of security fixes. The nightly check found it.
- One WebTorrent tracker that no longer answers was removed from the defaults.

## 2.1.0 (23 December 2026)
**New**
- Browser peers: BITTI speaks WebTorrent. People who download inside a web page can join your swarm, and you can get pieces from them. On by default, off while a proxy or a fixed network adapter is set.
- Tracker lists of other projects are collected and tested every day; BITTI prefers the ones that answered.
- Two more signatures on every release (Sigstore and GitHub attestation) and a software bill of materials.
- Links to the project page in both apps, the setup, the Windows app list and the browser extension.
- Setup is half the size it would be: the program inside is packed.

**Tested on a real Windows machine** for the first time: setup, firewall rule, app, browser peers both ways, uninstall. This runs on every change.

## 2.0.0 (23 December 2026)
**New**
- Can it finish: every torrent and file shows which pieces no connected peer has.
- Why not faster: the measured reason, in words.
- Piece parcels: missing pieces from a friend as a small checked file.
- Swarm diary, last copy warning, fake file stop.
- Downloads wait when a drive is removed or the disk is nearly full, then go on.
- In-app updates on Windows and Android, looked up once a day, checked by SHA-256. Can be turned off.
- New design on both platforms, new icon, new installer that asks for the firewall once.
- About 3,100 public trackers built in; unproven ones have the lowest priority.

**Fixed**
- A missing drive no longer clears the list of verified pieces.
- Honest peers are no longer banned for a bad piece they only helped with.
- NAT-PMP uses the port the router really gave, renews on time and works on a VPN adapter.
- Exclude patterns that start with `(?i)` work.
- Paused torrents show no speed; known good peers are tried at once after a restart.

**Android:** 2.0.0 has a new signing key. Uninstall any older BITTI first; downloaded files stay.
