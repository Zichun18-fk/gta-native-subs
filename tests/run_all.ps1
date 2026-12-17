param(
    [string]$EngineRoot = 'D:\GTA6_xbox\GTA6Subtitles-0.3.0'
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
$engineRoot = $EngineRoot
$gamesubApp = Join-Path $engineRoot 'GameSub\app'
$compatDll = Join-Path $gamesubApp 'gamesub\gamesub_compat.dll'
$python = Join-Path $engineRoot 'GameSub\runtime\python.exe'
$nativeTest = Join-Path $root 'build\native-test'
$policeDir = Join-Path $engineRoot 'GameSub\police'

function Invoke-Checked {
    param([string]$FilePath, [string[]]$Arguments)
    & $FilePath @Arguments
    if ($LASTEXITCODE -ne 0) {
        throw "Command failed with exit code ${LASTEXITCODE}: $FilePath $($Arguments -join ' ')"
    }
}

Invoke-Checked python @((Join-Path $root 'tools\validate_install.py'), $engineRoot)
& (Join-Path $root 'tests\build_native_test.ps1')
if ($LASTEXITCODE -ne 0) {
    throw 'native test build failed'
}

function Invoke-PythonScript {
    param([string]$Script, [string[]]$Arguments)
    Invoke-Checked $python (@('-X', 'utf8', (Join-Path $root "tests\$Script")) + $Arguments)
}

Invoke-PythonScript 'compare_native_fingerprint.py' @(
    '--gamesub-app', $gamesubApp,
    '--compat-dll', $compatDll,
    '--native-test', (Join-Path $nativeTest 'native_fingerprint_test.exe'),
    '--output-dir', (Join-Path $nativeTest 'fingerprint-regression')
)
Invoke-PythonScript 'compare_native_matcher.py' @(
    '--gamesub-app', $gamesubApp,
    '--compat-dll', $compatDll,
    '--native-test', (Join-Path $nativeTest 'native_match_test.exe'),
    '--workspace', (Join-Path $nativeTest 'match-regression')
)
foreach ($channel in @('radio', 'music', 'npc', 'police')) {
    Invoke-PythonScript 'compare_native_engine.py' @(
        '--gamesub-app', $gamesubApp,
        '--compat-dll', $compatDll,
        '--native-test', (Join-Path $nativeTest 'native_engine_test.exe'),
        '--workspace', (Join-Path $nativeTest "engine-$channel-regression"),
        '--channel', $channel
    )
}
foreach ($track in @(1, 3)) {
    Invoke-PythonScript 'compare_dct_template.py' @(
        '--gamesub-app', $gamesubApp,
        '--police-dir', $policeDir,
        '--native-test', (Join-Path $nativeTest 'dct_template_test.exe'),
        '--track', "$track",
        '--workspace', (Join-Path $nativeTest 'dct-regression')
    )
}
Invoke-PythonScript 'compare_waveform_verifier.py' @(
    '--gamesub-app', $gamesubApp,
    '--native-test', (Join-Path $nativeTest 'waveform_verify_test.exe'),
    '--workspace', (Join-Path $nativeTest 'waveform-regression')
)
Invoke-PythonScript 'compare_native_police.py' @(
    '--gamesub-app', $gamesubApp,
    '--compat-dll', $compatDll,
    '--native-test', (Join-Path $nativeTest 'native_police_test.exe'),
    '--workspace', (Join-Path $nativeTest 'police-regression')
)
Write-Host 'All native subsystem tests passed.'
