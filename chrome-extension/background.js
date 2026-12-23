// Send to BITTI - Manifest V3 service worker. No remote code, no content scripts, no page access.
// Approach: open a short-lived background tab and navigate it to the link. For magnet: URLs Chrome hands
// the URL to the registered magnet: handler (BITTI, once Windows lists it as the default). For .torrent
// links the tab triggers a normal download; opening that file starts BITTI (the .torrent default).
// Only the contextMenus permission is used: tabs.create/update/remove need no "tabs" permission here
// because the extension never reads tab URLs or titles.
const MENU_ID = "send-to-bitti";

chrome.runtime.onInstalled.addListener(() => {
  chrome.contextMenus.removeAll(() => {
    chrome.contextMenus.create({
      id: MENU_ID,
      title: "Send to BITTI",
      contexts: ["link"],
      targetUrlPatterns: ["magnet:*", "http://*/*.torrent", "https://*/*.torrent", "http://*/*.torrent?*", "https://*/*.torrent?*"]
    });
  });
});

chrome.contextMenus.onClicked.addListener((info) => {
  if (info.menuItemId !== MENU_ID || !info.linkUrl) return;
  const url = info.linkUrl;
  const isMagnet = /^magnet:/i.test(url);
  const isTorrent = /\.torrent(\?|#|$)/i.test(url) && /^https?:/i.test(url);
  if (!isMagnet && !isTorrent) return; // never touch anything else

  chrome.tabs.create({ url: "about:blank", active: false }, (tab) => {
    if (!tab || tab.id === undefined) return;
    chrome.tabs.update(tab.id, { url }, () => {
      // the external-protocol hand-off / download starts immediately; close the helper tab shortly after
      setTimeout(() => chrome.tabs.remove(tab.id, () => void chrome.runtime.lastError), isMagnet ? 1500 : 4000);
    });
  });
});
