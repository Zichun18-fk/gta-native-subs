param(
    [switch]$Clean
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $MyInvocation.MyCommand.Path
$build = Join-Path $root 'build'
$obj = Join-Path $build 'obj'
$dist = Join-Path $build 'dist'
$compileBatch = Join-Path $build 'compile.cmd'

if ($Clean) {
    $resolvedRoot = [System.IO.Path]::GetFullPath($root)
    $resolvedBuild = [System.IO.Path]::GetFullPath($build)
    if (-not $resolvedBuild.StartsWith($resolvedRoot, [System.StringComparison]::OrdinalIgnoreCase)) {
        throw "Refusing to clean a build path outside the project: $resolvedBuild"
    }
    if (Test-Path -LiteralPath $build) {
        Remove-Item -LiteralPath $build -Recurse -Force
    }
}

New-Item -ItemType Directory -Force -Path $obj, $dist | Out-Null

$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
if (-not (Test-Path -LiteralPath $vswhere)) {
    throw 'vswhere.exe was not found. Install Visual Studio Build Tools with the C++ workload.'
}

$install = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $install) {
    throw 'Visual Studio C++ Build Tools were not found.'
}

$vsDevCmd = Join-Path $install 'Common7\Tools\VsDevCmd.bat'
if (-not (Test-Path -LiteralPath $vsDevCmd)) {
    throw "VsDevCmd.bat was not found: $vsDevCmd"
}

$sources = Get-ChildItem -LiteralPath (Join-Path $root 'src') -Recurse -Filter '*.cpp' |
    Sort-Object FullName |
    ForEach-Object { '"' + $_.FullName + '"' }
$minhookSources = Get-ChildItem -LiteralPath (Join-Path $root 'third_party\minhook\src') -Recurse -Filter '*.c' |
    Sort-Object FullName |
    ForEach-Object { '"' + $_.FullName + '"' }
$minizSources = Get-ChildItem -LiteralPath (Join-Path $root 'third_party\miniz') -Filter '*.c' |
    Sort-Object FullName |
    ForEach-Object { '"' + $_.FullName + '"' }

$cl = @"
@echo off
call "$vsDevCmd" -arch=x64 -host_arch=x64 >nul
if errorlevel 1 exit /b %errorlevel%
cl /nologo /std:c++20 /EHsc /utf-8 /MT /O2 /W4 /permissive- /wd4201 /wd4206 /wd4244 /wd4310 /DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN /DNOMINMAX /D_CRT_SECURE_NO_WARNINGS /I"$root\src" /I"$root\third_party" /I"$root\third_party\minhook\include" /I"$root\third_party\minhook\src" /Fo:"$obj\\" /Fe:"$dist\gtasubs.asi" $($sources -join ' ') $($minhookSources -join ' ') $($minizSources -join ' ') /link /DLL /SUBSYSTEM:WINDOWS /DEBUG /PDB:"$dist\gtasubs.pdb" user32.lib gdi32.lib gdiplus.lib advapi32.lib ole32.lib oleaut32.lib mmdevapi.lib propsys.lib shell32.lib dwmapi.lib psapi.lib winsqlite3.lib comctl32.lib
"@

Set-Content -LiteralPath $compileBatch -Value $cl -Encoding ascii
& cmd.exe /d /c "`"$compileBatch`""
if ($LASTEXITCODE -ne 0) {
    exit $LASTEXITCODE
}

Copy-Item -LiteralPath (Join-Path $root 'config\gtasubs.ini') -Destination (Join-Path $dist 'gtasubs.ini') -Force
Write-Host "Built: $(Join-Path $dist 'gtasubs.asi')"

