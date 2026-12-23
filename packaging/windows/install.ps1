# SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
# SPDX-FileCopyrightText: 2026 Manoj Bhat
<#
 BITTI installer script (Windows 10/11, per-user, no admin needed except for the optional firewall rule).
 Run in PowerShell:   powershell -ExecutionPolicy Bypass -File .\install.ps1 -SetupUrl <url-to-BITTI-Setup.exe> -Sha256 <hash>
 Or with a local file: .\install.ps1 -SetupPath .\BITTI-Setup.exe -Sha256 <hash>
#>
param(
  [string]$SetupUrl,
  [string]$SetupPath,
  [string]$Sha256,
  [switch]$Firewall,
  [switch]$NoDesktop,
  [switch]$NoAutostart,
  [switch]$NoAssoc,
  [switch]$Launch,
  [string]$UpdateManifestUrl
)
$ErrorActionPreference = 'Stop'
if ([Environment]::OSVersion.Version.Major -lt 10) { throw 'Windows 10 or newer is required.' }
if (-not [Environment]::Is64BitOperatingSystem) { throw 'BITTI is 64-bit only.' }

if (-not $SetupPath) {
  if (-not $SetupUrl) { throw 'Give -SetupUrl or -SetupPath.' }
  $SetupPath = Join-Path $env:TEMP 'BITTI-Setup.exe'
  [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
  Write-Host "Downloading $SetupUrl"
  Invoke-WebRequest -Uri $SetupUrl -OutFile $SetupPath -UseBasicParsing
}
if (-not (Test-Path $SetupPath)) { throw "Not found: $SetupPath" }

$actual = (Get-FileHash -Algorithm SHA256 -Path $SetupPath).Hash.ToLower()
Write-Host "SHA-256: $actual"
if ($Sha256) {
  if ($actual -ne $Sha256.ToLower()) { Remove-Item $SetupPath -Force -ErrorAction SilentlyContinue; throw 'SHA-256 mismatch - file deleted, nothing installed.' }
  Write-Host 'Checksum OK.'
} else { Write-Warning 'No -Sha256 given: integrity NOT verified.' }

Unblock-File -Path $SetupPath
$a = @('/S')
if ($Firewall)    { $a += '/firewall' }
if ($NoDesktop)   { $a += '/nodesktop' }
if ($NoAutostart) { $a += '/noautostart' }
if ($NoAssoc)     { $a += '/noassoc' }
if ($Launch)      { $a += '/launch' }
Write-Host "Installing: $($a -join ' ')"
$p = Start-Process -FilePath $SetupPath -ArgumentList $a -Wait -PassThru
if ($p.ExitCode -ne 0) { throw "Installer exit code $($p.ExitCode). Log: $env:TEMP" }

$key = Get-ItemProperty 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\*' -ErrorAction SilentlyContinue | Where-Object { $_.DisplayName -like 'BITTI*' } | Select-Object -First 1
if ($key) { Write-Host "Installed: $($key.DisplayName) $($key.DisplayVersion) at $($key.InstallLocation)" } else { Write-Warning 'Installed entry not found in registry; check the installer log.' }

# Automatic updates: daily + at sign-in scheduled task (per user)
if ($UpdateManifestUrl) { & (Join-Path $PSScriptRoot 'update.ps1') -ManifestUrl $UpdateManifestUrl -Register -CheckOnly }

# Optional hardening/tuning that is safe and reversible
if (-not (Test-Path "$env:USERPROFILE\Downloads")) { New-Item -ItemType Directory -Path "$env:USERPROFILE\Downloads" | Out-Null }
Write-Host 'Done. Start BITTI from the Start menu.'
