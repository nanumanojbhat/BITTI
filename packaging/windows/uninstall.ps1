# SPDX-License-Identifier: MIT OR Apache-2.0 OR BSD-3-Clause OR MPL-2.0 OR GPL-3.0-or-later OR LGPL-3.0-or-later OR AGPL-3.0-or-later OR Unlicense OR 0BSD OR CC0-1.0
# SPDX-FileCopyrightText: 2026 Manoj Bhat
# Silent uninstall. Add -Purge to also delete settings and the torrent list in %APPDATA%\BITTI.
param([switch]$Purge)
$k = Get-ItemProperty 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\*' -ErrorAction SilentlyContinue | Where-Object { $_.DisplayName -like 'BITTI*' } | Select-Object -First 1
if (-not $k) { Write-Host 'BITTI is not installed.'; exit 0 }
$un = $k.UninstallString -replace ' /uninstall.*$',''
$un = $un.Trim('"')
$args = @('/uninstall','/S'); if ($Purge) { $args += '/purge' }
Start-Process -FilePath $un -ArgumentList $args -Wait
Write-Host 'Uninstalled.'
