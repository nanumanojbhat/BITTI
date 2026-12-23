# SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
# SPDX-FileCopyrightText: 2026 Manoj Bhat
<#
 BITTI updater (per-user, no admin). Reads an HTTPS update.json, compares with the installed version,
 downloads BITTI-Setup.exe, verifies SHA-256 and runs it silently (settings and torrents are kept).
 Manual run:   .\update.ps1 -ManifestUrl https://example.org/update.json
 Scheduled:    .\update.ps1 -Register -ManifestUrl https://example.org/update.json   (daily + at sign-in)
 Remove task:  .\update.ps1 -Unregister
 Manifest: {"version":"1.2.0","notes":"...","windows":{"url":"https://.../BITTI-Setup.exe","sha256":"<64 hex>"}}
#>
param([string]$ManifestUrl, [switch]$Register, [switch]$Unregister, [switch]$CheckOnly)
$ErrorActionPreference = 'Stop'
$task = 'BITTI Update'
$cfg  = Join-Path $env:APPDATA 'BITTI\update-url.txt'
if ($Unregister) { Unregister-ScheduledTask -TaskName $task -Confirm:$false -ErrorAction SilentlyContinue; Write-Host 'Update task removed.'; return }
if (-not $ManifestUrl -and (Test-Path $cfg)) { $ManifestUrl = (Get-Content $cfg -Raw).Trim() }
if (-not $ManifestUrl) { $ManifestUrl = 'https://github.com/nanumanojbhat/BITTI/releases/latest/download/update.json' }
if ($ManifestUrl -notlike 'https://*') { throw 'Manifest URL must be https://' }
New-Item -ItemType Directory -Force -Path (Split-Path $cfg) | Out-Null
Set-Content -Path $cfg -Value $ManifestUrl -Encoding ASCII

if ($Register) {
  $script = $MyInvocation.MyCommand.Path
  $act = New-ScheduledTaskAction -Execute 'powershell.exe' -Argument "-NoProfile -WindowStyle Hidden -ExecutionPolicy Bypass -File `"$script`""
  $trg = @((New-ScheduledTaskTrigger -Daily -At 11:00), (New-ScheduledTaskTrigger -AtLogOn -User $env:USERNAME))
  $set = New-ScheduledTaskSettingsSet -StartWhenAvailable -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries -ExecutionTimeLimit (New-TimeSpan -Minutes 20)
  Register-ScheduledTask -TaskName $task -Action $act -Trigger $trg -Settings $set -Force | Out-Null
  Write-Host "Scheduled task '$task' registered (daily 11:00 and at sign-in)."
}

[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
$m = Invoke-RestMethod -Uri $ManifestUrl -UseBasicParsing
if (-not $m.version -or -not $m.windows.url -or $m.windows.sha256.Length -ne 64 -or $m.windows.url -notlike 'https://*') { throw 'Manifest is incomplete.' }
$k = Get-ItemProperty 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\*' -ErrorAction SilentlyContinue | Where-Object { $_.DisplayName -like 'BITTI*' } | Select-Object -First 1
$cur = if ($k) { [version]($k.DisplayVersion -replace '[^0-9.].*$','') } else { [version]'0.0.0' }
$new = [version](($m.version) -replace '[^0-9.].*$','')
Write-Host "Installed: $cur   Latest: $new"
if ($new -le $cur) { Write-Host 'Up to date.'; return }
if ($CheckOnly) { Write-Host "Update available: $($m.version)"; return }

$f = Join-Path $env:TEMP "BITTI-Setup-$($m.version).exe"
Invoke-WebRequest -Uri $m.windows.url -OutFile $f -UseBasicParsing
$h = (Get-FileHash -Algorithm SHA256 -Path $f).Hash.ToLower()
if ($h -ne $m.windows.sha256.ToLower()) { Remove-Item $f -Force; throw 'SHA-256 mismatch. Download deleted, nothing installed.' }
Unblock-File $f
# BITTI must not be running while its files are replaced
Get-Process -Name BITTI -ErrorAction SilentlyContinue | ForEach-Object { $_.CloseMainWindow() | Out-Null }
Start-Sleep -Seconds 3
Get-Process -Name BITTI -ErrorAction SilentlyContinue | Stop-Process -Force
$p = Start-Process -FilePath $f -ArgumentList '/S','/launch' -Wait -PassThru
if ($p.ExitCode -ne 0) { throw "Installer exit code $($p.ExitCode)" }
Remove-Item $f -Force -ErrorAction SilentlyContinue
Write-Host "Updated to $($m.version)."
