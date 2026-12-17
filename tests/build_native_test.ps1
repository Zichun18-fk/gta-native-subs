$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
$build = Join-Path $root 'build\native-test'
New-Item -ItemType Directory -Force -Path $build, (Join-Path $build 'fp'), (Join-Path $build 'match'), (Join-Path $build 'engine'), (Join-Path $build 'dct'), (Join-Path $build 'dct\wave'), (Join-Path $build 'police') | Out-Null

$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
$install = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
$vsDevCmd = Join-Path $install 'Common7\Tools\VsDevCmd.bat'

$batch = @"
@echo off
call "$vsDevCmd" -arch=x64 -host_arch=x64 >nul
cl /nologo /std:c++20 /EHsc /utf-8 /MT /O2 /W4 /DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN /DNOMINMAX /I"$root\src" /I"$root\third_party" "$root\src\Common.cpp" "$root\src\native\GameSubCompat.cpp" "$root\src\native\Fingerprint.cpp" "$root\tests\native_fingerprint_test.cpp" /Fe:"$build\native_fingerprint_test.exe" /Fo:"$build\\fp\\"
cl /nologo /std:c++20 /EHsc /utf-8 /MT /O2 /W4 /DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN /DNOMINMAX /I"$root\src" /I"$root\third_party" "$root\src\Common.cpp" "$root\src\native\GameSubCompat.cpp" "$root\src\native\Fingerprint.cpp" "$root\src\native\NpyArray.cpp" "$root\src\native\CompactMatcher.cpp" "$root\tests\native_match_test.cpp" /Fe:"$build\native_match_test.exe" /Fo:"$build\\match\\" /link winsqlite3.lib
cl /nologo /std:c++20 /EHsc /utf-8 /MT /O2 /W4 /DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN /DNOMINMAX /I"$root\src" /I"$root\third_party" "$root\src\Common.cpp" "$root\src\Logger.cpp" "$root\src\native\GameSubCompat.cpp" "$root\src\native\Fingerprint.cpp" "$root\src\native\NpyArray.cpp" "$root\src\native\CompactMatcher.cpp" "$root\src\native\WaveformTemplates.cpp" "$root\src\native\WaveformVerifier.cpp" "$root\src\native\PoliceNativeMatcher.cpp" "$root\third_party\miniz\miniz_tinfl.c" "$root\src\WaveAudioTracker.cpp" "$root\src\NativeMatchEngine.cpp" "$root\tests\native_engine_test.cpp" /Fe:"$build\native_engine_test.exe" /Fo:"$build\\engine\\" /link winsqlite3.lib psapi.lib
cl /nologo /std:c++20 /EHsc /utf-8 /MT /O2 /W4 /DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN /DNOMINMAX /I"$root\src" /I"$root\third_party" "$root\src\Common.cpp" "$root\src\native\WaveformTemplates.cpp" "$root\third_party\miniz\miniz_tinfl.c" "$root\tests\dct_template_test.cpp" /Fe:"$build\dct_template_test.exe" /Fo:"$build\\dct\\"
cl /nologo /std:c++20 /EHsc /utf-8 /MT /O2 /W4 /DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN /DNOMINMAX /I"$root\src" /I"$root\third_party" "$root\src\native\WaveformVerifier.cpp" "$root\tests\waveform_verify_test.cpp" /Fe:"$build\waveform_verify_test.exe" /Fo:"$build\\dct\\wave\\"
cl /nologo /std:c++20 /EHsc /utf-8 /MT /O2 /W4 /DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN /DNOMINMAX /I"$root\src" /I"$root\third_party" "$root\src\Common.cpp" "$root\src\native\GameSubCompat.cpp" "$root\src\native\Fingerprint.cpp" "$root\src\native\NpyArray.cpp" "$root\src\native\WaveformTemplates.cpp" "$root\src\native\WaveformVerifier.cpp" "$root\src\native\PoliceNativeMatcher.cpp" "$root\third_party\miniz\miniz_tinfl.c" "$root\tests\native_police_test.cpp" /Fe:"$build\native_police_test.exe" /Fo:"$build\\police\\" /link winsqlite3.lib
"@
$compile = Join-Path $build 'compile.cmd'
Set-Content -LiteralPath $compile -Value $batch -Encoding ascii
& cmd.exe /d /c "`"$compile`""
if ($LASTEXITCODE -ne 0) {
    exit $LASTEXITCODE
}
Write-Host "Built: $(Join-Path $build 'native_fingerprint_test.exe')"

