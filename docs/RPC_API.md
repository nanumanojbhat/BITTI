# BITTI engine JSON-RPC API (Android daemon `libbitti.so`)

Transport: HTTP POST `http://127.0.0.1:<port>/rpc`, header `X-Api-Key: <key>` (the key is in `<data>/rpc.key`), body JSON-RPC 2.0 `{"jsonrpc":"2.0","id":1,"method":"...","params":{...}}`. Success: `result`. Failure: `error:{code,message}`.

Error codes: `-32601` unknown method, `-32602` bad parameter, `-32000` operation failed (message explains), `-32001` no torrent with that `id` (new methods only). Number fields are always finite (NaN/inf are written as 0). Unknown/absent fields must still be read with `opt*` getters.

Methods marked **NEW** were added in this round. All others pre-existed and are unchanged.

## Torrents

### torrents.list -> [torrent]
Fields that existed: `id, name, hash, state, progress(0..1), size, downloaded, uploaded, dlRate, ulRate (bytes/s), ratio, peers (connected), seeds (connected seeds), eta (s, -1 unknown), category, savePath, error, vaulted, workflow`.
`state` is one of `paused, queued, checking, metadata, downloading, seeding, error, finished`.

**NEW** fields on every item:

| field | type | meaning |
|---|---|---|
| swarmSeeds, swarmPeers | int | tracker scrape totals, -1 unknown. Swarm leechers = swarmPeers - swarmSeeds when both >= 0 |
| availability | double | distributed copies (>= 0, clamped to 1e6) |
| sequential, forceStart | bool | |
| dlLimit, ulLimit | int | per-torrent limit in KiB/s, 0 = unlimited |
| queuePos | int | 0 = top of the queue |
| numPieces, havePieces | int | 0 until metadata is known |
| pieceLen | int64 | bytes |
| addedTime, completedTime | int64 | unix seconds, 0 = none |
| activeSecs | int64 | seconds the torrent has been active |
| trackersWorking, trackersTotal | int | |
| connectable | bool | incoming connections have been seen |
| comment | string | from the .torrent, may be empty |
| isPrivate | bool | |
| wantedSize, wantedDone | int64 | bytes of the selected (non-skipped) files and how much of them is done |
| checkProgress | double 0..1 | hash-check progress |
| webSeeds | int | BEP 19 HTTP seeds |
| hasMeta | bool | false while a magnet is still fetching metadata |
| moving, moveProgress | bool, 0..1 | data relocation in progress |
| knownPeers, triedPeers | int | stall diagnostics (candidate addresses known / already tried) |

### torrents.add {uri | torrentBase64, savePath?, paused?, category?} -> {id, note}
### torrents.pause / resume / recheck {id} -> true
### torrents.remove {id, deleteFiles?} -> true
### torrents.setCategory {id, category} -> true
### torrents.files {id} -> [{index, path, size, done, priority}]  (priority 0 skip, 1 normal)
### torrents.setFilePriority {id, index, priority} -> true
### torrents.magnet {id} -> string
(These existing methods answer `true` / an empty result even for an unknown id.)

### torrents.peers {id} -> [peer]  NEW
`{addr, client, flags, transport ("TCP" or the micro-sign + "TP"), dl, ul (bytes/s), progress (0..1), downloaded, uploaded (bytes), incoming (bool), encrypted (bool)}`, sorted busiest first. Only handshaken, live peers are listed. `flags`: D/d downloading from / interested in them, U/u uploading to / they are interested, I incoming, S snubbed, X PEX, E encrypted, F fast extension, P uTP.

### torrents.trackers {id} -> [tracker]  NEW
`{url, status (text), seeds, leechers (-1 unknown), peersGot, nextIn (seconds to next announce, -1 when busy or the torrent is not active), working (bool), isDefault (built-in public tracker)}`.

### torrents.setForceStart {id, on} -> true  NEW
Ignores the queue limit and clears a user pause.

### torrents.setSequential {id, on} -> true  NEW

### torrents.setSuperSeed {id, on} -> true  (2.1.6)
Super seeding (BEP 16) while this is the only full copy. Kept across restarts. `superSeed` in torrents.list is the switch, `superNow` tells whether it is at work.

### torrents.setLimits {id, dlKiB?, ulKiB?} -> true  NEW
KiB/s, 0 = unlimited. A field that is left out keeps its current value.

### torrents.reannounce {id} -> true  NEW
Asks every idle tracker to announce now and also triggers a fresh DHT/LSD lookup and peer retry (`eng::Reannounce` + `eng::FindMorePeers`).

### torrents.queueMove {id, where} -> true  NEW
`where` is `top`, `up`, `down` or `bottom`. Error -32602 for any other value. `queuePos` 0 is the top.

### torrents.pauseAll / torrents.resumeAll {} -> true  NEW
Resume-all also clears error states back to paused.

### torrents.setMove {id, path} -> true  NEW
Relocates the data to `path` on an engine worker thread; the call returns at once. Watch `moving` / `moveProgress` in torrents.list; a failure shows up in `error`. Errors: -32602 empty path; -32000 when metadata is not available yet, or a move or hash check is already running.

## Streaming
### stream.url {id, file} -> http url   (error -32000 "No such file")
### stream.open {id, file} -> true       (not available on Android: returns -32000)

## Search
### search {query} -> {results:[{provider, title, url, magnet, size, detail}], error}
Blocking; can take up to ~20 s per provider.

## Settings
### settings.get -> {downloadDir, dlLimit, ulLimit, maxActiveDownloads, seedRatio, dht, pex, utp, encryption, port, maxPeersPerTorrent, maxPeersGlobal, uploadSlots, upnp, natpmp, lsd, addPublicTrackers, connRate, connTimeoutMs, maxHalfOpen, sockBufKiB, statLog}
### settings.set {any subset of the above except port} -> true
**NEW** keys (PERF round): `maxPeersPerTorrent` 5..400 (default 200), `maxPeersGlobal` 20..900 (Android daemon clamps to 600), `uploadSlots` 1..50, `upnp`/`natpmp`/`lsd`/`addPublicTrackers` bool, `connRate` new connection attempts per second 5..300 (default 40), `connTimeoutMs` 2000..30000 (6000), `maxHalfOpen` 10..400 (120), `sockBufKiB` 0..8192 (0 = kernel auto-tune), `statLog` bool (10 s summary in engine.log). `upnp`/`natpmp`/`lsd` are re-applied by the daemon launch arguments at every start (`--no-upnp`, `--lsd`).
Limits are KiB/s, `encryption` 0 plaintext only, 1 prefer, 2 require.

## Discovery and diagnostics (PERF round)
### torrents.addPeer {id, addr} -> true  **NEW**
`addr` is `1.2.3.4:6881`, `[v6]:port` or `host:port` (names are resolved on a worker thread, so a bad name does not error). -32001 unknown id, -32602 bad addr.

### torrents.diagnose {id} -> object  **NEW**
`{id, state, hasMeta, isPrivate, peers:{live, seeds, connecting, handshaking, incoming, secondsSinceLastPeer (-1 never), retryStep}, trackers:{total, working, busy, failing, waiting, errors:[{error,count}]}, dht:{enabled, nodes}, pex, lsd, candidates:{known, tried, untried, banned, worked, bySource:{manual,tracker,dht,pex,lsd,other}}, connections:{attempts, succeeded, failures:{timeout, refused, unreachable, closed, badHandshake, encryption, utp, other}}, network:{listenPort, incomingSeen, upnp, natpmp}, hints:[string]}`. `hints` are plain-English sentences explaining a lack of peers, most important first. -32001 unknown id.

### session.stats -> object  **NEW**
`{dlRate, ulRate, sessionDownloaded, sessionUploaded, uptimeSec, torrents, active, peers, seeds, halfOpen, port, incomingSeen, dht:{nodes, known, lookups, queriesSent, responses, peersFound, bootstrapped}, trackers:{ok, failed, peersReceived, working, total}, dns:{cacheHits, lookups, failures, merged, viaPhoneResolver, viaPublicDns, viaDoh, viaBuiltinTable, cacheEntries, negativeEntries}, connections:{attempts, succeeded, failures:{...as above}}, pexPeers, lsdPeers, upnp, natpmp, route, networkChanges}`. Counters are since the daemon started. `torrents.reannounce` now also re-queries the DHT immediately.

## Sources round (SOURCES_PLAN WP0-WP10; every item below is additive, no existing name changed)
### torrents.addTrackers {id, urls:[string] | url:string} -> {added, private, rejected:[string]}  **NEW**
`udp://`, `http://`, `https://` only (max 100 per call; one string may hold several lines). Duplicates are ignored; a built-in public tracker the user adds by hand becomes the user's own (`manual:true`, never skipped by the health table, kept in the resume file). A **private** torrent (BEP 27) ignores extra trackers: `{added:0, private:true, rejected:[all]}`. -32001 unknown id, -32602 no urls.
### torrents.removeTracker {id, url} -> {removed, builtin}  **NEW**
Removes a tracker of the torrent (its own or a manual one). `builtin:true` = it is one of the public-list trackers and cannot be removed (turn `addPublicTrackers` off instead).
### torrents.listTrackers {id} -> [tracker]  **NEW**
Same answer as `torrents.trackers`; both now also carry `manual` (added by the user). Tracker object: `{url, status, seeds, leechers, peersGot, nextIn (s, -1 = busy / not active), working, isDefault (public list), manual}`.
### torrents.addPeers {id, addrs:[string]} -> {added, rejected:[string]}  **NEW**
Loop over `torrents.addPeer` (`ip:port`, `[v6]:port`, `host:port`; max 200 per call).
### torrents.webSeeds {id} -> [{url, status, bytes, rate, active, fails}]  **NEW**
BEP 19 `url-list` / magnet `ws=` seeds. `torrents.list` rows additionally carry `webSeedsActive, webSeedBytes, webSeedRate` (the existing `webSeeds` = count).
### torrents.dhtScrape {id} -> {seeds, peers, ageSec, pending}  **NEW**
BEP 33 swarm-size estimate from the DHT without announcing (`seeds`/`peers` -1 = unknown yet, `ageSec` -1 = never asked). The first call starts the lookup (re-asked at most every 5 min); poll again after a few seconds. Estimates come from bloom filters (+-10-20 %), not exact counts. Private torrents and DHT-off return -1 / pending false.
### trackers.list {health?:bool} -> {count, udp, http, https, healthy, skipped, known, updatedAt, sources:[{name, ok, count, ms, at}], health?:[{url, fails, ms, skipped, lastOk}]}  **NEW**
The merged public tracker list (built-in + ngosang best / best_ip / all_udp / all_http / all_https / all_ip + XIU2 best + cf.trackerslist + newtrackon, no cap; about 3,100 unproven built-in trackers are kept at the lowest priority, see TRACKERS.md). `healthy` = answered last time, `skipped` = 5 failures in a row, paused for 10 min (public trackers only, never the torrent's own, never after `torrents.reannounce`). `health:true` adds the worst 100 rows of the health table. `updatedAt` 0 = never fetched this run (built-ins in use).
### trackers.refresh {} -> true  **NEW**
Re-fetch the lists now (also happens on a network change and every 12 h).
### settings.get / settings.set: new keys  **NEW**
`extraTrackers` (string, newline separated URLs, added to every non-private torrent, max 20000 chars), `ipv6Trackers` (bool, default true: also announce to UDP trackers over IPv6 when the phone has a global IPv6 address), `dhtIpv6` (bool, default true), `dhtBep42` (bool, default true: node id derived from the external address), `utpMtu4` (576..1400, default 1400), `utpMtu6` (576..1400, default 1200), `mseTimeoutMs` (default 5000), `hsTimeoutMs` / `handshakeTimeoutMs` (plain handshake timeout, default 8000; get returns it as `handshakeTimeoutMs`). `utpSynTimeoutMs` (default 3000), `webSeedPipeline` (requests in flight per web seed, default 4), `webSeedConns` (web seeds used at once, default 4), `webSeedRangeKiB` (target range per request, default 4096), `announceRate` (tracker announces started per second overall, default 30).
### torrents.diagnose: new key `throughput`  **NEW**
`{unchokedUs, chokingUs, interestedSent, outstandingRequests, mseHandshaking, peersTcp, peersUtp, rateTcp, rateUtp, rateWeb (bytes/s), wasted, webSeeds, webSeedsActive, webSeedBytes, peerRateHistogram:[<10, 10-50, 50-200, >200 KB/s peer counts]}`. `unchokedUs / (unchokedUs+chokingUs)` is the first number to read for a slow torrent: below ~20 % the swarm, not the engine, is the limit.
### session.stats: new keys  **NEW**
`throughput:{unchokedUs, chokingUs, interestedSent, outstandingRequests, handshaking, mseHandshaking, peersTcp, peersUtp, rateTcp, rateUtp, rateWeb, bytesTcp, bytesUtp, bytesWeb, chokeEvents, chokePerMin, wasted, hashFails, requestTimeouts, rejects, webActive, peerRateHistogram, failuresTcp:{...}, failuresUtp:{...}}` (failure groups as in `connections.failures`, counted separately per transport), `engineLoop:{avgMs, maxMs}` (10 s window), `disk:{queuedBytes, partialBytes, writtenBytes, jobs, jobAvgMs, jobMaxMs}`, `utp:{mtu4, mtu6, immediateAcks, rcvBuf (bytes the kernel granted), arrivalTimestamps (SO_TIMESTAMPNS accepted)}`, `webSeedPool:{connectionsOpened, connectionsReused}`; `dht` gains `nodes6, known6, idCompliant, externalIp4, externalIp6, scrapes`; `trackers` gains `ipv6:{ok, failed, peersReceived}, udpOk, httpOk`. Every 10 s engine.log also gets a `[stat+]` line with the same session numbers (unch/choked/intr/outreq, per-transport peers/KB/s/MB, rate histogram, loop avg/max ms, disk queue and job ms, waste/hashfail/reqto/rej, per-transport failures, dht6 nodes/known, id42) and, per active downloading torrent (max 4), a `[stat] #id name: … unch= intr= outreq= tcp=n@K/s utp=n@K/s web=K/s` line.

## Misc
### ping -> "pong"
### stats -> {dlRate, ulRate, peers, active, dhtNodes, port, network, app}
### vault.list -> [{id, name, status}], vault.release {id} -> bool

## Skipped
Nothing from the requested list was skipped; every method has a real `eng::` function behind it (`GetPeers, GetTrackers, SetForceStart, SetSequential, SetTorrentLimits, Reannounce, MoveQueue, PauseAll, ResumeAll, MoveStorage`). No engine code outside `engine_rpc.cpp` was changed.

## Verification (what was and was not tested)
Run under `qemu-aarch64-static` with magnets of invented hashes and no usable network: all new fields present and valid JSON; every new method returned well-formed results; ids 999 / missing id gave -32001; bad `where` / empty `path` gave -32602; `queueMove` reordered three torrents as expected; pauseAll/resumeAll flipped states; setMove on a torrent with metadata was NOT exercised (no real torrent available offline), only the refusal before metadata and the engine's move path on a metadata-less torrent. Peers lists were empty (no network), so the peer JSON shape was not seen with real rows.

## Insight round (2.0.0)
`torrents.list` adds `map` (64 characters: `a..j` tenths of that part present, `A..J` the same but some of it is with no connected peer, `x` skipped), `reach` (0..1 share connected peers can take this to, -1 unknown), `missNobody` (pieces with no connected peer), `finishText`, `waitWhy` (drive missing, disk full), `reality` / `realityText` (first bytes checked against the file type: 0 no opinion, 1 matches, 2 odd, 3 really a program or an archive), `diary`, `speedText`, `speedCause`.
`torrents.files` adds `verdict` and `missing`.

### torrents.doctor {id} -> object
Share of the last 300 one-second samples per cause, and one sentence. Says that it is still measuring for the first 30 samples.
### torrents.lastCopy {id} -> {warn, text}
`warn` is true when removing or pausing may take the last visible full copy out of the swarm.
### pieces.need {id} -> string
A `bitti-need:1:` text that lists the missing pieces. Holds the info-hash; private torrents are refused.
### pieces.export {need, path, maxBytes?} -> {pieces}
### pieces.import {path} -> {id, pieces, note}
Every piece is checked against the torrent's own hash before it is written.
### update.check {url, current, platform} -> {available, version, url, sha256, notes}
`url` must be https. An entry without an https link and a 64-digit checksum is never offered.

Settings: `minFreeMB` (stop before the disk is full), `fakeGuard`, `excludeRegex` (a leading `(?i)` is accepted).

## 2.1.0
`webrtc` (bool, settings.get / set): browser (WebTorrent) peers. `torrents.peers.transport` can be `WebRTC`. `torrents.trackers` lists `wss://` trackers too.

### Proxy, VPN binding, offline mode (2.1.2)
`settings.get` / `settings.set` keys: `proxyType` (0 off, 1 SOCKS5, 2 HTTP), `proxyHost`, `proxyPort`, `proxyUser`, `proxyPass` (write only; `proxyPassSet` tells whether one is stored), `proxyPeers`, `proxyTrackers`, `proxyStrict` (no UDP, no incoming), `bindAdapter`, `killSwitch`, `offline`, `dnsFallback`. Read only: `networkStatus` (text), `networkBlocked`.

`bindAdapter` is an adapter name, or `name#connection=address,address` when the caller knows the addresses (the Android app does this). A new `#connection` closes every socket and binds again even if the address is the same. `vpn=` without an address blocks everything while `killSwitch` is on.
