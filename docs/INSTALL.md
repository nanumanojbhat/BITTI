# Installing BITTI

BITTI ships for **Windows 10/11 (64-bit)** and **Android 8.0+ (arm64)**. There is **no iOS build** (see section 4).

> All files: https://github.com/nanumanojbhat/BITTI/releases/latest . Each release has `SHA256SUMS.txt`; how to check signatures: [SIGNING.md](SIGNING.md).

---

## 1. Windows: full installation (installable and updatable, not portable)

`BITTI-Setup-2.1.1.exe` installs per user (no administrator rights), adds Start-menu and optional desktop shortcuts, registers magnet/.torrent handling, registers in *Apps & features*, and updates in place when you run a newer Setup.

### 1.1 Requirements
- Windows 10 or 11, 64-bit. About 10 MB free on the system drive.
- Internet access. Open a TCP/UDP port only if you want better incoming connectivity (section 1.5).

### 1.2 Step by step (graphical)
1. Download `BITTI-Setup-2.1.1.exe` from https://github.com/nanumanojbhat/BITTI/releases/download/v2.1.1/BITTI-Setup-2.1.1.exe.
2. Open PowerShell and verify it:
   ```powershell
   cd $env:USERPROFILE\Downloads
   Get-FileHash .\BITTI-Setup-2.1.1.exe -Algorithm SHA256
   ```
   The hash must equal the one on the release page (`SHA256SUMS.txt`). If not, delete the file.
3. Double-click `BITTI-Setup-2.1.1.exe`. If SmartScreen says "Windows protected your PC", the publisher is not known to Microsoft: choose *More info* then *Run anyway* only after the hash matched.
4. Pick the options (desktop shortcut, start with Windows, make BITTI the default for magnet/.torrent, firewall rule) and press Install.
5. Start BITTI from the Start menu. Downloads go to `%USERPROFILE%\Downloads`.

### 1.3 Step by step (PowerShell, unattended)
```powershell
# one-time, current session only
Set-ExecutionPolicy -Scope Process -ExecutionPolicy Bypass -Force

# download the script and installer
$base = 'https://github.com/nanumanojbhat/BITTI/releases/download/v2.1.1'
Invoke-WebRequest "$base/BITTI-Setup-2.1.1.exe" -OutFile "$env:TEMP\BITTI-Setup-2.1.1.exe"
Invoke-WebRequest "$base/SHA256SUMS.txt"  -OutFile "$env:TEMP\SHA256SUMS.txt"
$want = ((Select-String -Path "$env:TEMP\SHA256SUMS.txt" -Pattern 'BITTI-Setup-2.1.1.exe').Line -split '\s+')[0]

# install (checks the hash, silent, per-user)
.\packaging\windows\install.ps1 -SetupPath "$env:TEMP\BITTI-Setup-2.1.1.exe" -Sha256 $want -Launch
```
Switches of `install.ps1`: `-Firewall` (adds the inbound rule, one UAC prompt), `-NoDesktop`, `-NoAutostart`, `-NoAssoc`, `-Launch`.

Raw installer flags (same thing without the script): `BITTI-Setup-2.1.1.exe /S [/firewall] [/nodesktop] [/noautostart] [/noassoc] [/launch]`.

### 1.4 Update
BITTI looks for a new version once a day and shows *Update now*. It checks the SHA-256 before it installs, and settings and torrents stay. You can also press *Check for updates* in the About window, or turn the daily look off there.

Without the app: run a newer setup, or `.\packaging\windows\update.ps1` (`-Register` makes a daily task, `-Unregister` removes it).

### 1.5 Settings with PowerShell
Open the listening port (use the port shown in BITTI Settings; example 51413), run PowerShell **as Administrator**:
```powershell
New-NetFirewallRule -DisplayName 'BITTI TCP' -Direction Inbound -Protocol TCP -LocalPort 51413 -Action Allow -Profile Private,Domain
New-NetFirewallRule -DisplayName 'BITTI UDP' -Direction Inbound -Protocol UDP -LocalPort 51413 -Action Allow -Profile Private,Domain
```
Exclude the download folder from Defender real-time scanning only if you accept the risk (normally not needed):
```powershell
Add-MpPreference -ExclusionPath "$env:USERPROFILE\Downloads"   # Administrator; remove with Remove-MpPreference
```
Start BITTI at sign-in (the installer option does this; manual equivalent):
```powershell
$exe = (Get-ItemProperty 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\*' | ? DisplayName -like 'BITTI*').InstallLocation
Set-ItemProperty 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run' -Name BITTI -Value "`"$exe\BITTI.exe`" --tray"
```
Check that magnet links are handled by BITTI:
```powershell
(Get-ItemProperty 'HKCU:\Software\Classes\magnet\shell\open\command' -ErrorAction SilentlyContinue).'(default)'
```
Prevent sleep during downloads (Administrator, optional):
```powershell
powercfg /change standby-timeout-ac 0
```

### 1.6 Uninstall
Settings > Apps > BITTI > Uninstall, or:
```powershell
.\packaging\windows\uninstall.ps1          # keep settings
.\packaging\windows\uninstall.ps1 -Purge   # also delete %APPDATA%\BITTI
```

### 1.7 Chrome / Edge extension (send magnet links to BITTI)
1. Download `chrome-extension.zip` from the release page and unzip it.
2. Open `chrome://extensions`, enable *Developer mode*, choose *Load unpacked*, select the folder.
3. In the extension options enter the RPC URL `http://127.0.0.1:<port>/rpc` and the key from BITTI Settings.

---

## 2. Android: sideload (no Play Store)

Needs Android 8.0 (API 26) or newer on an **arm64** phone. 

### 2.1 On the phone only
1. Download `BITTI-2.1.1.apk` from https://github.com/nanumanojbhat/BITTI/releases/download/v2.1.1/BITTI-2.1.1.apk in the phone browser.
2. Check the hash (optional, from a file manager with checksum support, or via section 2.2).
3. Open the downloaded file. Android asks to allow installs from this source: *Settings > Install unknown apps >* pick the browser or file manager *> Allow from this source*. Go back and press Install.
4. If Play Protect warns about an unknown developer, choose *More details > Install anyway* (the build is signed with the project key, not a Play Store key).
5. Open BITTI, accept the notification permission (needed for the foreground download service) and, on Android 12+, allow it to ignore battery optimisation for long downloads.

### 2.2 From a PC with ADB (checksum-verified, can also update)
1. Phone: *Settings > About phone >* tap *Build number* 7 times; then *Developer options > USB debugging* on.
2. PC (PowerShell): get Google's platform-tools. Official page: https://developer.android.com/tools/releases/platform-tools . Direct: https://dl.google.com/android/repository/platform-tools-latest-windows.zip
   ```powershell
   Invoke-WebRequest https://dl.google.com/android/repository/platform-tools-latest-windows.zip -OutFile $env:TEMP\pt.zip
   Expand-Archive $env:TEMP\pt.zip -DestinationPath $env:USERPROFILE\platform-tools -Force
   $adb = "$env:USERPROFILE\platform-tools\platform-tools\adb.exe"
   & $adb devices            # accept the RSA prompt on the phone
   ```
3. Verify and install:
   ```powershell
   (Get-FileHash .\BITTI-2.1.1.apk -Algorithm SHA256).Hash
   & $adb install -r .\BITTI-2.1.1.apk          # -r keeps data when updating
   & $adb shell am start -n com.manojbhat.bitti/.MainActivity
   ```
4. Wireless variant (Android 11+): *Developer options > Wireless debugging > Pair device with pairing code*, then `& $adb pair <ip:port>` and `& $adb connect <ip:port>`.

### 2.3 Updating and removing
- In-app: BITTI looks for a new version once a day. By hand: Settings > About > *Check for updates*. The APK is checked by SHA-256 and handed to the Android installer.
- From a version before 2.0.0: uninstall first, the signing key changed. From 2.0.0 the update installs over it. Downloaded files stay.
- Update: install a newer APK signed with the same key over the old one (`adb install -r`). A different signing key forces uninstall first.
- Remove: `& $adb uninstall com.manojbhat.bitti`

### 2.4 If it crashes
BITTI shows a crash screen with Copy and Share buttons; send that text in an issue. `adb logcat -d | Select-String bitti` gives the system log.

---

## 2b. First-run permissions (Android)
One card on first launch asks for: All files access (Downloads), Notifications, Keep running (battery exemption), Live notification (Android 16 Live Updates, status-bar chip) and Install updates. The camera notch/cutout needs no permission; the UI already draws into it. Each can be changed later in Android Settings > Apps > BITTI.

---

## 3. Building from source
See `README.md` (Windows: mingw-w64 cross build; Android: NDK-less aarch64 static daemon plus aapt/javac build).

---

## 4. iOS / iPhone

**There is no BITTI for iOS and an APK cannot be installed on iOS.** Apple allows sideloading only native iOS apps (`.ipa`), and BITTI has no iOS port. Apple's rules also make BitTorrent clients hard to run on iOS. Practical options:
- Run BITTI on a Windows PC or an Android device and fetch the finished files to the iPhone over the network (shared folder, or the file transfer app of your choice).
- A real iOS port would need a separate native app that links the engine; it is not planned in this release and no download for it exists. Any site offering a "BITTI iOS IPA" is not from this project.

---

## 5. Sources and references
- Android platform-tools: https://developer.android.com/tools/releases/platform-tools
- ADB usage: https://developer.android.com/tools/adb
- Install unknown apps (Android): https://support.google.com/android/answer/12123624 
- BitTorrent Enhancement Proposals: https://www.bittorrent.org/beps/bep_0000.html
