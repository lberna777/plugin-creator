# Chiamato da "Installa Mikro Bridge.cmd". Non serve essere amministratore.
$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot
$app = Join-Path $env:LOCALAPPDATA 'Programs\Mikro Bridge'

Get-Process 'Mikro Bridge' -ErrorAction SilentlyContinue | ForEach-Object { $_.CloseMainWindow() | Out-Null; $_.WaitForExit(5000) | Out-Null }
New-Item -ItemType Directory -Force $app | Out-Null
Copy-Item (Join-Path $here 'Mikro Bridge.exe') $app -Force
Unblock-File (Join-Path $app 'Mikro Bridge.exe')

$link = (New-Object -ComObject WScript.Shell).CreateShortcut((Join-Path ([Environment]::GetFolderPath('Programs')) 'Mikro Bridge.lnk'))
$link.TargetPath = Join-Path $app 'Mikro Bridge.exe'
$link.Save()

$fl = Join-Path ([Environment]::GetFolderPath('MyDocuments')) 'Image-Line\FL Studio\Settings\Hardware\Mikro Bridge'
New-Item -ItemType Directory -Force $fl | Out-Null
Copy-Item (Join-Path $here 'device_MikroBridge.py') $fl -Force

Write-Host "App:    $app"
Write-Host "Script: $fl"
Write-Host 'Fatto. Apri Mikro Bridge dal menu Start, poi segui il punto 3 di LEGGIMI.txt.'
