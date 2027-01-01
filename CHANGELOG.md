# Changelog

## 2.1.9 (1 January 2027)
A security-hardening release for Windows and Android, from a full audit of the code that reads data off the network.

**Fixed**
- A remote peer could crash BITTI with a single malformed message (an out-of-range "don't have" piece number). Fixed, with a test.
- A peer could make BITTI hold unbounded memory by asking for data and never reading the answers, and a flood of metadata or hash requests could do the same. The amount BITTI buffers for one peer is now capped, and a peer that will not drain it is dropped.
- A malformed DHT packet could read past the end of a buffer. The query is now rejected.
- Session keys, the remote-control key and DHT tokens are now drawn from the operating system's secure random generator, not an internal one.
- A peer could no longer hand BITTI tracker addresses inside the home network or on the same PC; such addresses are ignored.
- On Windows, BITTI's local control port is now opened exclusively, so another program cannot bind the same port.
- Several values shared between threads are now accessed safely (found with a thread-race checker).
- Hash answers for v2 torrents are served from a cached tree, so a peer cannot make BITTI rebuild it for every request.

No new features, and nothing changes in day-to-day use.

## 2.1.8 (24 December 2026)
**Android only for now.** Windows stays on 2.1.5, because Microsoft Defender flags the new setup (`Wacatac.B!ml`, a machine-learning guess we believe is wrong). It follows once the setup is signed by a publisher Windows knows.

**New**
- The DHT works through a SOCKS5 proxy, if the proxy relays UDP. In strict mode it used to be switched off; now its traffic goes through the proxy, with no open port and no name lookup beside it. If the proxy stops relaying, the DHT stops too: in strict mode nothing falls back to the normal line. Outside strict mode, a proxy without UDP support still means a direct DHT, as before.
- Windows: when a tracker or DHT name cannot be looked up, BITTI asks Cloudflare or Google over an encrypted connection, as the Android app already could. Never used with a VPN adapter, a proxy or Offline mode.

**Better**
- With a VPN adapter or a proxy set, BITTI offers peers the encrypted handshake first. Peers that only speak plain are still accepted.
- Local peer discovery stays off whenever a proxy is set. Outside strict mode its local broadcast went around the proxy.

**Unchanged with a proxy**: UDP trackers are skipped, and peers are reached over TCP, not uTP.

## 2.1.7 (23 December 2026)
- The Windows setup carries BITTI packed again, the way 2.1.5 did. Microsoft Defender's machine-learning check flagged the unpacked 2.1.6 setup (a false alarm, `Wacatac.B!ml`); the packed form it had passed. The download is about 3 MB again.
- Every release is now shown to about 70 antivirus engines before it is published, and a build that Defender flags is held back automatically.
- Same engine as 2.1.6 (super seeding, more than 1,024 connections).

## 2.1.6 (23 December 2026)
**New**
- Super seeding, for when you have the only full copy: everybody is given different pieces and has to share them. Off by default. In our test with slow uploaders the seed sent about a fifth less, and everybody finished a third later or more. It stops by itself once another full copy exists. Windows: right-click a torrent. Android: the torrent's menu.
- More than 1,024 connections at once, up to 2,000 if you ask for it (Settings). The default stays as it was.

**Better**
- The Windows setup carries BITTI as it is, not packed. Antivirus programs distrust what they cannot read, and Trend Micro's guessing engine had flagged the setup. The download grows from 3 to 6 MB.
- Every release goes to VirusTotal, and the page and README show the answer, good or bad.

## 2.1.5 (23 December 2026)
**Android: notification buttons do their job on the spot**
- **Quit** in the notification quits right there. BITTI no longer opens and no longer asks again. Downloads are saved and resume the next time you start it.
- **Show folder** goes straight to your file manager instead of passing through BITTI.
- The extra "Open" button on finished downloads is gone. Tapping the notification does the same.
- Pause all, Resume all and the speed limit already worked without opening the app.

## 2.1.4 (23 December 2026)
- Quitting no longer races with lookups that are still running. It could crash on the way out, after everything was already saved. Found by the new memory checks
- RSS dates with a nonsense time zone no longer upset the date
- The "no data for" time stays right when the clock is set back
- Android: "Open folder" ignores torrent names that are not a plain folder name

## 2.1.3 (23 December 2026)
**Security**
- The public magnet cache is gone, on Android and Windows. It asked itorrents.org, which attackers took over in 2026 to spread malware. It was on by default on Android. BITTI checked every answer against the magnet's hash, so an altered torrent would have been refused, but the site could see your IP address and the torrent's hash.
- A magnet link that names itorrents.org as its source is no longer followed there. File lists come from peers.

## 2.1.2 (23 December 2026)
**New**
- Hybrid torrents join both swarms, v1 and v2. Magnet links carry both hashes, and a v2-only magnet of a hybrid torrent now becomes a normal entry.
- Android: SOCKS5 and HTTP proxy (Windows already had it).
- Android: VPN lock, off by default. Every connection is tied to the VPN's own address and replaced when the VPN reconnects; the pause stays as a second layer. Tested on a PC, not yet on a real phone.
- Offline mode on both: no update check, tracker lists, public DNS or magnet cache. Torrents still work.
- Android: public DNS as a backup can be switched off.

**Documents**
- `PRIVACY.md` lists every connection BITTI makes. The README and page have a legal notice.

**Better**
- Swarm diary counts quarter hours in UTC, so travelling does not shift what it learned. Old diaries are converted.
- Last copy warning stays quiet when the other people together already hold every piece.
- Fake file stop also catches installers (MSI), Mac programs and scripts with a media name, checks WebP pictures, and looks at small files too.
- Why not faster mentions a port that may be closed.

**Fixed**
- Windows: RSS feeds ignored a chosen VPN adapter and used the normal line.
- A proxy name that cannot be found no longer freezes the app.
- Program and setup icons are stored the way Windows documents it, because File Explorer could show a blank one.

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
