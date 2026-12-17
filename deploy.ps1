param(
    [Alias('ClancyMods')]
    [string]$ModsDirectory = 'D:\GTA6_xbox\Clancy-1.9.3\mods'
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $MyInvocation.MyCommand.Path
$dist = Join-Path $root 'build\dist'
$asi = Join-Path $dist 'gtasubs.asi'
$config = Join-Path $dist 'gtasubs.ini'

if (-not (Test-Path -LiteralPath $asi)) {
    throw "Build output not found: $asi. Run build.ps1 first."
}

New-Item -ItemType Directory -Force -Path $ModsDirectory | Out-Null
Copy-Item -LiteralPath $asi -Destination (Join-Path $ModsDirectory 'gtasubs.asi') -Force
Copy-Item -LiteralPath $config -Destination (Join-Path $ModsDirectory 'gtasubs.ini') -Force
$eventMap = Join-Path $dist 'gtasubs-data\event-map.sqlite'
if (Test-Path -LiteralPath $eventMap) {
    $dataDirectory = Join-Path $ModsDirectory 'gtasubs-data'
    New-Item -ItemType Directory -Force -Path $dataDirectory | Out-Null
    Copy-Item -LiteralPath $eventMap -Destination (Join-Path $dataDirectory 'event-map.sqlite') -Force
}
$waveMap = Join-Path $dist 'gtasubs-data\wave-map.sqlite'
if (Test-Path -LiteralPath $waveMap) {
    $dataDirectory = Join-Path $ModsDirectory 'gtasubs-data'
    New-Item -ItemType Directory -Force -Path $dataDirectory | Out-Null
    Copy-Item -LiteralPath $waveMap -Destination (Join-Path $dataDirectory 'wave-map.sqlite') -Force
}
$fontDirectory = Join-Path $dist 'gtasubs-data\fonts'
if (Test-Path -LiteralPath $fontDirectory) {
    $targetFontDirectory = Join-Path $ModsDirectory 'gtasubs-data\fonts'
    New-Item -ItemType Directory -Force -Path $targetFontDirectory | Out-Null
    Get-ChildItem -LiteralPath $fontDirectory -Filter 'OPPOSans-*.ttf' -File | ForEach-Object {
        Copy-Item -LiteralPath $_.FullName -Destination (Join-Path $targetFontDirectory $_.Name) -Force
    }
}
Write-Host "Deployed to $ModsDirectory"

