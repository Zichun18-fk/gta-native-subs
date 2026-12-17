param(
    [string]$Version = ''
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
$dist = Join-Path $root 'build\dist'
$releaseRoot = Join-Path $root 'build\release'
$asi = Join-Path $dist 'gtasubs.asi'
$ini = Join-Path $dist 'gtasubs.ini'

if (-not (Test-Path -LiteralPath $asi) -or -not (Test-Path -LiteralPath $ini)) {
    throw 'Build outputs are missing. Run build.ps1 first.'
}

if (-not $Version) {
    $common = Get-Content -LiteralPath (Join-Path $root 'src\Common.h') -Raw
    if ($common -match 'kModVersion\[\]\s*=\s*L"([^"]+)"') {
        $Version = $Matches[1]
    } else {
        throw 'Could not determine version from src\Common.h'
    }
}

$resolvedReleaseRoot = [System.IO.Path]::GetFullPath($releaseRoot)
$expectedPrefix = [System.IO.Path]::GetFullPath((Join-Path $root 'build'))
if (-not $resolvedReleaseRoot.StartsWith($expectedPrefix, [System.StringComparison]::OrdinalIgnoreCase)) {
    throw "Unsafe release output path: $resolvedReleaseRoot"
}

$stage = Join-Path $releaseRoot "gtasubs-native-subs-$Version"
if (Test-Path -LiteralPath $stage) {
    Remove-Item -LiteralPath $stage -Recurse -Force
}
New-Item -ItemType Directory -Force -Path $stage | Out-Null

Copy-Item -LiteralPath $asi -Destination (Join-Path $stage 'gtasubs.asi') -Force
Copy-Item -LiteralPath $ini -Destination (Join-Path $stage 'gtasubs.ini') -Force
Copy-Item -LiteralPath (Join-Path $root 'README.md') -Destination (Join-Path $stage 'README.md') -Force
Copy-Item -LiteralPath (Join-Path $root 'CHANGELOG.md') -Destination (Join-Path $stage 'CHANGELOG.md') -Force
Copy-Item -LiteralPath (Join-Path $root 'LICENSE') -Destination (Join-Path $stage 'LICENSE') -Force
Copy-Item -LiteralPath (Join-Path $root 'THIRD_PARTY_NOTICES.md') -Destination (Join-Path $stage 'THIRD_PARTY_NOTICES.md') -Force
Copy-Item -LiteralPath (Join-Path $root 'install.ps1') -Destination (Join-Path $stage 'install.ps1') -Force
Copy-Item -LiteralPath (Join-Path $root 'Install-GTANativeSubs.cmd') -Destination (Join-Path $stage 'Install-GTANativeSubs.cmd') -Force

$docs = Join-Path $stage 'docs'
New-Item -ItemType Directory -Force -Path $docs | Out-Null
Copy-Item -LiteralPath (Join-Path $root 'docs\GOTY_UPGRADE_PLAN.md') -Destination (Join-Path $docs 'GOTY_UPGRADE_PLAN.md') -Force
$images = Join-Path $root 'docs\images'
if (Test-Path -LiteralPath $images) {
    Copy-Item -LiteralPath $images -Destination (Join-Path $docs 'images') -Recurse -Force
}

$tools = Join-Path $stage 'tools'
New-Item -ItemType Directory -Force -Path $tools | Out-Null
Copy-Item -LiteralPath (Join-Path $root 'tools\build_wave_map.py') -Destination (Join-Path $tools 'build_wave_map.py') -Force
Copy-Item -LiteralPath (Join-Path $root 'tools\build_event_map.py') -Destination (Join-Path $tools 'build_event_map.py') -Force
Copy-Item -LiteralPath (Join-Path $root 'tools\fetch_oppo_sans.py') -Destination (Join-Path $tools 'fetch_oppo_sans.py') -Force

$zip = Join-Path $releaseRoot "gtasubs-native-subs-$Version-win64.zip"
if (Test-Path -LiteralPath $zip) {
    Remove-Item -LiteralPath $zip -Force
}
Compress-Archive -Path (Join-Path $stage '*') -DestinationPath $zip -CompressionLevel Optimal
$hash = (Get-FileHash -LiteralPath $zip -Algorithm SHA256).Hash.ToLowerInvariant()
[System.IO.File]::WriteAllText("$zip.sha256", "$hash  $(Split-Path -Leaf $zip)`n", [System.Text.Encoding]::ASCII)

Write-Host "Version: $Version"
Write-Host "Release archive: $zip"
Write-Host "SHA256: $hash"
