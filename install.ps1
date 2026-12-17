param(
    [ValidateSet('Auto', 'Vodka', 'Clancy', 'Both')]
    [string]$Target = 'Auto',

    [string]$ModsDirectory = '',

    [switch]$ForceConfig,

    [switch]$DryRun
)

$ErrorActionPreference = 'Stop'
$scriptRoot = [System.IO.Path]::GetFullPath($PSScriptRoot)

function Find-PayloadDirectory {
    $built = Join-Path $scriptRoot 'build\dist'
    if ((Test-Path -LiteralPath (Join-Path $built 'gtasubs.asi')) -and
        (Test-Path -LiteralPath (Join-Path $built 'gtasubs.ini'))) {
        return $built
    }
    if ((Test-Path -LiteralPath (Join-Path $scriptRoot 'gtasubs.asi')) -and
        (Test-Path -LiteralPath (Join-Path $scriptRoot 'gtasubs.ini'))) {
        return $scriptRoot
    }
    $buildScript = Join-Path $scriptRoot 'build.ps1'
    if (Test-Path -LiteralPath $buildScript) {
        Write-Host 'Build output not found; building gtasubs.asi...'
        & $buildScript
        if ($LASTEXITCODE -ne 0) {
            throw 'build.ps1 failed.'
        }
        if ((Test-Path -LiteralPath (Join-Path $built 'gtasubs.asi')) -and
            (Test-Path -LiteralPath (Join-Path $built 'gtasubs.ini'))) {
            return $built
        }
    }
    throw 'gtasubs.asi / gtasubs.ini not found. Extract the full release archive or run build.ps1 first.'
}

function Get-SearchParents {
    $parents = [System.Collections.Generic.List[string]]::new()
    $add = {
        param([string]$Path)
        if (-not $Path) {
            return
        }
        $full = [System.IO.Path]::GetFullPath($Path)
        if ((Test-Path -LiteralPath $full -PathType Container) -and
            -not $parents.Contains($full)) {
            $parents.Add($full)
        }
    }

    if ($env:GTASUBS_SEARCH_ROOT) {
        & $add $env:GTASUBS_SEARCH_ROOT
    }
    $cursor = $scriptRoot
    for ($index = 0; $index -lt 4; $index++) {
        & $add $cursor
        & $add (Join-Path $cursor 'GTA6_xbox')
        $cursor = Split-Path -Parent $cursor
        if (-not $cursor) {
            break
        }
    }
    foreach ($drive in Get-PSDrive -PSProvider FileSystem) {
        if ($drive.Root) {
            & $add (Join-Path $drive.Root 'GTA6_xbox')
        }
    }
    return $parents.ToArray()
}

function Find-ModsDirectory {
    param(
        [ValidateSet('Vodka', 'Clancy')]
        [string]$Kind
    )

    $environmentName = if ($Kind -eq 'Vodka') { 'GTASUBS_VODKA_MODS' } else { 'GTASUBS_CLANCY_MODS' }
    if ([Environment]::GetEnvironmentVariable($environmentName)) {
        $fromEnvironment = [Environment]::GetEnvironmentVariable($environmentName)
        if (Test-Path -LiteralPath $fromEnvironment -PathType Container) {
            return [System.IO.Path]::GetFullPath($fromEnvironment)
        }
    }

    $pattern = if ($Kind -eq 'Vodka') { 'Vodka*' } else { 'Clancy*' }
    $executable = if ($Kind -eq 'Vodka') { 'vodka.exe' } else { 'clancy.exe' }
    $candidates = [System.Collections.Generic.List[object]]::new()
    foreach ($parent in Get-SearchParents) {
        foreach ($directory in Get-ChildItem -LiteralPath $parent -Directory -Filter $pattern `
                -ErrorAction SilentlyContinue) {
            $mods = Join-Path $directory.FullName 'mods'
            $hasHost = (Test-Path -LiteralPath (Join-Path $directory.FullName $executable)) -or
                       (Test-Path -LiteralPath $mods -PathType Container)
            if ($hasHost -and -not ($candidates | Where-Object { $_.Mods -eq $mods })) {
                $candidates.Add([pscustomobject]@{
                    Mods = [System.IO.Path]::GetFullPath($mods)
                    Updated = $directory.LastWriteTimeUtc
                })
            }
        }
    }
    $best = $candidates | Sort-Object Updated -Descending | Select-Object -First 1
    if ($best) {
        return $best.Mods
    }
    return $null
}

$payload = Find-PayloadDirectory
$targets = [System.Collections.Generic.List[string]]::new()

if ($ModsDirectory) {
    $targets.Add([System.IO.Path]::GetFullPath($ModsDirectory))
} else {
    if ($Target -in @('Auto', 'Vodka', 'Both')) {
        $vodka = Find-ModsDirectory 'Vodka'
        if ($vodka) {
            $targets.Add($vodka)
        } elseif ($Target -eq 'Vodka' -or $Target -eq 'Both') {
            throw 'Vodka mods directory was not found. Use -ModsDirectory or set GTASUBS_VODKA_MODS.'
        }
    }
    if ($Target -in @('Auto', 'Clancy', 'Both')) {
        $clancy = Find-ModsDirectory 'Clancy'
        if ($clancy) {
            $targets.Add($clancy)
        } elseif ($Target -eq 'Clancy' -or $Target -eq 'Both') {
            throw 'Clancy mods directory was not found. Use -ModsDirectory or set GTASUBS_CLANCY_MODS.'
        }
    }
}

if ($targets.Count -eq 0) {
    throw 'No Vodka or Clancy installation was detected. Use -ModsDirectory "D:\...\mods" or set GTASUBS_VODKA_MODS / GTASUBS_CLANCY_MODS.'
}

Write-Host "Payload: $payload"
foreach ($mods in $targets) {
    Write-Host "Target:  $mods"
    if ($DryRun) {
        continue
    }
    try {
        New-Item -ItemType Directory -Force -Path $mods | Out-Null
        Copy-Item -LiteralPath (Join-Path $payload 'gtasubs.asi') `
            -Destination (Join-Path $mods 'gtasubs.asi') -Force
        $targetConfig = Join-Path $mods 'gtasubs.ini'
        if (-not (Test-Path -LiteralPath $targetConfig) -or $ForceConfig) {
            Copy-Item -LiteralPath (Join-Path $payload 'gtasubs.ini') `
                -Destination $targetConfig -Force
            Write-Host '  Installed default gtasubs.ini.'
        } else {
            Write-Host '  Kept existing gtasubs.ini.'
        }

        $payloadData = Join-Path $payload 'gtasubs-data'
        if (Test-Path -LiteralPath $payloadData -PathType Container) {
            $targetData = Join-Path $mods 'gtasubs-data'
            New-Item -ItemType Directory -Force -Path $targetData | Out-Null
            foreach ($file in @('event-map.sqlite', 'wave-map.sqlite')) {
                $sourceFile = Join-Path $payloadData $file
                if (Test-Path -LiteralPath $sourceFile -PathType Leaf) {
                    Copy-Item -LiteralPath $sourceFile -Destination (Join-Path $targetData $file) -Force
                    Write-Host "  Installed $file."
                }
            }
            $payloadFonts = Join-Path $payloadData 'fonts'
            if (Test-Path -LiteralPath $payloadFonts -PathType Container) {
                $targetFonts = Join-Path $targetData 'fonts'
                New-Item -ItemType Directory -Force -Path $targetFonts | Out-Null
                foreach ($font in Get-ChildItem -LiteralPath $payloadFonts -Filter 'OPPOSans-*.ttf' `
                        -File -ErrorAction SilentlyContinue) {
                    Copy-Item -LiteralPath $font.FullName -Destination (Join-Path $targetFonts $font.Name) -Force
                }
                Write-Host '  Installed local OPPO Sans files.'
            }
        }
        Write-Host '  Installation complete.'
    } catch {
        throw "Failed to install into $mods. Close the game and launcher, then run again. $($_.Exception.Message)"
    }
}

if (-not $DryRun) {
    Write-Host ''
    Write-Host 'GTA Native Subs is installed. Start the game through Vodka or Clancy.'
    Write-Host 'Hotkeys: Ctrl+F6 captions, Ctrl+F7 settings.'
}
