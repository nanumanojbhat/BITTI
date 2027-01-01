# Privacy

BITTI collects no telemetry and no analytics, and sends no crash or usage report on its own. It has no account, no advertising code and no server of its own. The only way a report leaves your device is if you tap "Send report" yourself (see below). Nothing about you or your torrents is sent to the developer.

A torrent program still has to talk to other computers. This is every connection the engine, the apps and the project page make in version 2.1.9, taken from the source code. Whoever is at the other end can see your IP address, unless you use your own VPN or proxy, and handles it under their own rules.

## BITTI's own requests
**Offline mode** (Windows: Settings, Connection. Android: Settings, Privacy & Security) stops all of these.

| What | Who is asked | When | What they learn | Own switch |
|---|---|---|---|---|
| Update check | GitHub | Once a day, and when you press the button | Your IP address and that BITTI asked | Yes. Copies from the Microsoft Store never ask |
| Update download | GitHub | Only when you agree to an update | Your IP address | Yes, you choose |
| Tracker lists | GitHub (this project, ngosang, XIU2), jsDelivr as a reserve, cf.trackerslist.com, newtrackon.com | At start and every 12 hours | Your IP address. Not your torrents | Offline mode |
| Public DNS | Cloudflare, Google; on Android also Quad9 | The normal DNS fails (on Android also when it is slow) | Your IP address and the name being looked up, usually a tracker | Yes. Never used with VPN lock, a chosen VPN adapter or a proxy |

A magnet link's file list comes from peers. BITTI asks no public torrent cache for it. Up to version 2.1.2 there was one, itorrents.org, on by default on Android; it was taken over by attackers in 2026 and has been removed.

## Torrent traffic
This is how BitTorrent works. It is public: **anyone in the same swarm can see your IP address and which torrent it belongs to.** Offline mode does not stop it.

| What | Who | When |
|---|---|---|
| Peers, including browsers | Other people sharing the same torrent, over TCP, uTP or WebRTC | While a torrent is active |
| Trackers | The torrent's own, the public ones BITTI adds, and any you add. They get the info-hash, your port and how much you moved | While a torrent is active. Public ones can be switched off and are never added to private torrents |
| DHT | router.bittorrent.com, router.utorrent.com, dht.transmissionbt.com, dht.libtorrent.org, dht.aelitis.com, router.bitcomet.com, dht.anacrolix.link, router.silotis.us, router.bittorrent.cloud, router.bt.ouinet.work and four fixed addresses to get started, then other people's programs | From the moment BITTI starts, while DHT is on |
| Browser peers (WebTorrent) | tracker.openwebtorrent.com, tracker.webtorrent.dev, and the STUN servers of Cloudflare and Google, which tell BITTI its public address | While a torrent is active and browser peers are on. Off with a proxy or a chosen VPN adapter |
| Web seeds and linked .torrent files | Web servers named inside a torrent or magnet link | When the torrent uses them. itorrents.org is never asked, even if a magnet names it |
| Your own network | Your router (UPnP, NAT-PMP) and other devices on it (local peer discovery) | While switched on |

## Only when you ask
| What | Who is asked |
|---|---|
| Search | The sources you have switched on. Internet Archive (archive.org) is built in; any other is one you added. They get your search words, straight from your device |
| Adding a web link | The server in that link |
| RSS feeds | The feeds you added, on the schedule you chose |
| IRC announces | The IRC server you entered. Off by default |
| Leak test (Windows) | api.ipify.org, which answers with your public address |
| Hand-over to aria2 or WebTorrent | Programs you installed yourself. They make their own connections |
| Links to the project page | Opened in your browser |
| Remote control and streaming | Nothing leaves by itself. Off by default on Windows and for your own network only if you allow it. On Android it listens inside the phone only |

The browser extension passes the link you right-click to BITTI. It reads no pages and makes no requests of its own.

## The project page
nanumanojbhat.github.io/BITTI is hosted by GitHub Pages and asks GitHub (api.github.com and raw.githubusercontent.com) for the version, the download count and the last VirusTotal result. It sets no cookies and has no analytics. A file you drop on the fake-file test is read in your browser and never uploaded. The project shows every release (setup and APK) to VirusTotal. The apps never send anything there.

## Sending a report (only if you choose)
After a crash, or from Settings → Advanced on Android, you can send the developer a crash report or the recent log to help fix a bug. This is entirely manual and off unless you tap it: BITTI has no reporting server and uploads nothing in the background. Before the report is shown or sent, BITTI removes the parts of a log that could reveal what you are downloading — peer IP addresses, info-hashes, magnet links and file paths. You see the full text first and choose where it goes (email, a messaging app, anywhere) through the system share sheet.

## What stays on your device
Settings, torrents, resume data, the swarm diary, download history and logs. A proxy password is encrypted by Windows, or kept in the app's private storage on Android, and is never part of a backup. Uninstall, or delete the BITTI data folder, to remove it all.

## VPN and proxy
They route BITTI's connections. They are best-effort controls, not a promise of anonymity. With a VPN adapter chosen on Windows, name lookups still go through Windows.

Found a connection that is not listed? That is a bug: https://github.com/nanumanojbhat/BITTI/issues
