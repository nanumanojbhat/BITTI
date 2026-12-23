# Trackers
BITTI ships with about 3,100 public trackers. They are in three groups:
1. The torrent's own trackers. Always first.
2. Well-known public trackers and the lists BITTI refreshes every 12 hours (ngosang/trackerslist, XIU2/TrackersListCollection, cf.trackerslist.com, newtrackon.com).
3. A long tail of 2,933 collected from public lists. **These were not tested for being alive.** They get the lowest priority, wait longer after each failure, and can never use the last 40 of the 96 announce workers, so they cannot slow the good ones.

Left out: addresses with a personal passkey, private-network addresses, malformed ones, and 579 on public blocklists or known dead.

Private torrents (BEP 27) use only their own trackers. Public trackers can be turned off in Settings.
More trackers find more peers only when a tracker knows your torrent. Many know none.
