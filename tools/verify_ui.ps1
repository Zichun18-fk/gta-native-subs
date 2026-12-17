param(
    [string]$AsiPath = '',
    [string]$RunDirectory = ''
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
if (-not $AsiPath) {
    $AsiPath = Join-Path $root 'build\dist\gtasubs.asi'
}
if (-not $RunDirectory) {
    $RunDirectory = Join-Path $root 'build\ui-behavior'
}

$AsiPath = [System.IO.Path]::GetFullPath($AsiPath)
$RunDirectory = [System.IO.Path]::GetFullPath($RunDirectory)
if (-not (Test-Path -LiteralPath $AsiPath)) {
    throw "Build output not found: $AsiPath"
}

New-Item -ItemType Directory -Force -Path $RunDirectory | Out-Null
Copy-Item -LiteralPath $AsiPath -Destination (Join-Path $RunDirectory 'gtasubs.asi') -Force
$fontSource = Join-Path $root 'build\dist\gtasubs-data\fonts'
if (Test-Path -LiteralPath $fontSource) {
    $fontTarget = Join-Path $RunDirectory 'gtasubs-data\fonts'
    New-Item -ItemType Directory -Force -Path $fontTarget | Out-Null
    Get-ChildItem -LiteralPath $fontSource -Filter 'OPPOSans-*.ttf' -File | ForEach-Object {
        Copy-Item -LiteralPath $_.FullName -Destination (Join-Path $fontTarget $_.Name) -Force
    }
}
$configPath = Join-Path $RunDirectory 'gtasubs.ini'
$config = Get-Content -LiteralPath (Join-Path $root 'config\gtasubs.demo.ini') -Raw |
    ConvertFrom-Json
$config.overlay.showPanelOnStart = $true
$config | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath $configPath -Encoding utf8

Add-Type -AssemblyName System.Drawing
Add-Type @"
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Text;

public static class GtaSubsUiTestNative {
    public delegate bool EnumWindowsProc(IntPtr window, IntPtr parameter);
    public delegate bool EnumChildProc(IntPtr window, IntPtr parameter);

    [StructLayout(LayoutKind.Sequential)]
    public struct RECT { public int Left, Top, Right, Bottom; }

    [StructLayout(LayoutKind.Sequential)]
    public struct GUITHREADINFO {
        public uint cbSize;
        public uint flags;
        public IntPtr hwndActive;
        public IntPtr hwndFocus;
        public IntPtr hwndCapture;
        public IntPtr hwndMenuOwner;
        public IntPtr hwndMoveSize;
        public IntPtr hwndCaret;
        public RECT rcCaret;
    }

    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    public static extern IntPtr LoadLibraryW(string path);

    [DllImport("user32.dll")]
    public static extern bool EnumWindows(EnumWindowsProc callback, IntPtr parameter);

    [DllImport("user32.dll")]
    public static extern bool EnumChildWindows(IntPtr parent, EnumChildProc callback, IntPtr parameter);

    [DllImport("user32.dll")]
    public static extern uint GetWindowThreadProcessId(IntPtr window, out uint processId);

    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    public static extern int GetClassNameW(IntPtr window, StringBuilder className, int capacity);

    [DllImport("user32.dll")]
    public static extern IntPtr GetDlgItem(IntPtr window, int id);

    [DllImport("user32.dll")]
    public static extern bool IsWindowVisible(IntPtr window);

    [DllImport("user32.dll")]
    public static extern bool IsChild(IntPtr parent, IntPtr window);

    [DllImport("user32.dll")]
    public static extern IntPtr SendMessageW(IntPtr window, uint message, IntPtr wParam, IntPtr lParam);

    [DllImport("user32.dll")]
    public static extern bool PostMessageW(IntPtr window, uint message, IntPtr wParam, IntPtr lParam);

    [DllImport("user32.dll")]
    public static extern bool GetWindowRect(IntPtr window, out RECT rect);

    [DllImport("user32.dll")]
    public static extern bool GetGUIThreadInfo(uint threadId, ref GUITHREADINFO info);

    [DllImport("user32.dll")]
    public static extern bool PrintWindow(IntPtr window, IntPtr dc, uint flags);

    public static IntPtr FindWindowForProcess(uint processId, string expectedClass) {
        IntPtr found = IntPtr.Zero;
        EnumWindows((window, _) => {
            uint owner;
            GetWindowThreadProcessId(window, out owner);
            if (owner != processId) return true;
            var className = new StringBuilder(128);
            GetClassNameW(window, className, className.Capacity);
            if (className.ToString() == expectedClass) {
                found = window;
                return false;
            }
            return true;
        }, IntPtr.Zero);
        return found;
    }

    public static IntPtr[] FindWindowsForProcess(uint processId, string expectedClass) {
        var found = new List<IntPtr>();
        EnumWindows((window, _) => {
            uint owner;
            GetWindowThreadProcessId(window, out owner);
            if (owner != processId) return true;
            var className = new StringBuilder(128);
            GetClassNameW(window, className, className.Capacity);
            if (className.ToString() == expectedClass && IsWindowVisible(window)) {
                found.Add(window);
            }
            return true;
        }, IntPtr.Zero);
        return found.ToArray();
    }
}
"@

function Assert-True {
    param(
        [bool]$Condition,
        [string]$Message
    )
    if (-not $Condition) {
        throw $Message
    }
}

function Save-Window {
    param(
        [IntPtr]$Window,
        [string]$Path
    )
    $rect = New-Object GtaSubsUiTestNative+RECT
    [void][GtaSubsUiTestNative]::GetWindowRect($Window, [ref]$rect)
    $bitmap = New-Object System.Drawing.Bitmap ($rect.Right - $rect.Left), ($rect.Bottom - $rect.Top)
    $graphics = [System.Drawing.Graphics]::FromImage($bitmap)
    $dc = $graphics.GetHdc()
    [void][GtaSubsUiTestNative]::PrintWindow($Window, $dc, 2)
    $graphics.ReleaseHdc($dc)
    $graphics.Dispose()
    $directory = Split-Path -Parent $Path
    if ($directory) {
        New-Item -ItemType Directory -Force -Path $directory | Out-Null
    }
    $bitmap.Save($Path, [System.Drawing.Imaging.ImageFormat]::Png)
    $bitmap.Dispose()
}

function Set-Check {
    param(
        [IntPtr]$Settings,
        [int]$ControlId,
        [bool]$Value
    )
    $control = [GtaSubsUiTestNative]::GetDlgItem($Settings, $ControlId)
    Assert-True ($control -ne [IntPtr]::Zero) "Control $ControlId not found"
    $current = [GtaSubsUiTestNative]::SendMessageW(
        $control, 0x00F0, [IntPtr]::Zero, [IntPtr]::Zero).ToInt64() -eq 1
    if ($current -ne $Value) {
        [void][GtaSubsUiTestNative]::SendMessageW(
            $control, 0x00F5, [IntPtr]::Zero, [IntPtr]::Zero)
    }
    $updated = [GtaSubsUiTestNative]::SendMessageW(
        $control, 0x00F0, [IntPtr]::Zero, [IntPtr]::Zero).ToInt64() -eq 1
    Assert-True ($updated -eq $Value) "Control $ControlId did not reach state $Value"
}

function Set-Slider {
    param(
        [IntPtr]$Settings,
        [int]$ControlId,
        [int]$Value
    )
    $control = [GtaSubsUiTestNative]::GetDlgItem($Settings, $ControlId)
    Assert-True ($control -ne [IntPtr]::Zero) "Slider $ControlId not found"
    [void][GtaSubsUiTestNative]::SendMessageW(
        $control, 0x0405, [IntPtr]1, [IntPtr]$Value)
    [void][GtaSubsUiTestNative]::SendMessageW(
        $Settings, 0x0114, [IntPtr]::Zero, $control)
}

function Click-Radio {
    param(
        [IntPtr]$Settings,
        [int]$ControlId
    )
    $control = [GtaSubsUiTestNative]::GetDlgItem($Settings, $ControlId)
    Assert-True ($control -ne [IntPtr]::Zero) "Radio control $ControlId not found"
    [void][GtaSubsUiTestNative]::SendMessageW(
        $control, 0x00F5, [IntPtr]::Zero, [IntPtr]::Zero)
}

function Click-Control {
    param(
        [IntPtr]$Settings,
        [int]$ControlId
    )
    $control = [GtaSubsUiTestNative]::GetDlgItem($Settings, $ControlId)
    Assert-True ($control -ne [IntPtr]::Zero) "Control $ControlId not found"
    [void][GtaSubsUiTestNative]::SendMessageW(
        $control, 0x00F5, [IntPtr]::Zero, [IntPtr]::Zero)
}

$module = [GtaSubsUiTestNative]::LoadLibraryW((Join-Path $RunDirectory 'gtasubs.asi'))
if ($module -eq [IntPtr]::Zero) {
    throw "LoadLibraryW failed: $([System.Runtime.InteropServices.Marshal]::GetLastWin32Error())"
}

$overlay = [IntPtr]::Zero
try {
    Start-Sleep -Milliseconds 900
    $processId = [uint32]$PID
    $overlay = [GtaSubsUiTestNative]::FindWindowForProcess($processId, 'GtaSubsNativeOverlay')
    $settings = [GtaSubsUiTestNative]::FindWindowForProcess($processId, 'GtaSubsSettingsWindow')
    Assert-True ($overlay -ne [IntPtr]::Zero) 'Overlay window was not created'
    Assert-True ($settings -ne [IntPtr]::Zero) 'Settings window was not created'
    Assert-True ([GtaSubsUiTestNative]::IsWindowVisible($settings)) 'Settings did not open'

    $zoneWindows = [GtaSubsUiTestNative]::FindWindowsForProcess(
        $processId, 'GtaSubsNativeOverlay')
    Assert-True ($zoneWindows.Count -eq 3) 'Expected three visible overlay zones'
    $zoneRects = @()
    foreach ($zoneWindow in $zoneWindows) {
        $zoneRect = New-Object GtaSubsUiTestNative+RECT
        Assert-True ([GtaSubsUiTestNative]::GetWindowRect($zoneWindow, [ref]$zoneRect)) `
            'Could not read overlay zone bounds'
        $zoneRects += $zoneRect
    }
    $sortedZones = $zoneRects | Sort-Object Left
    $mediaRect = $sortedZones[0]
    $policeRect = $sortedZones[-1]
    $npcRect = $zoneRects | Sort-Object Top | Select-Object -Last 1
    Assert-True ($mediaRect.Left -lt $policeRect.Left) 'Media and police zones overlap horizontally'
    Assert-True ($npcRect.Top -gt $mediaRect.Top) 'NPC zone is not below the media zone'
    Assert-True (($npcRect.Right - $npcRect.Left) -gt ($mediaRect.Right - $mediaRect.Left)) `
        'NPC zone is not wider than the media zone'

    $threadId = [GtaSubsUiTestNative]::GetWindowThreadProcessId($settings, [ref]$processId)
    [void][GtaSubsUiTestNative]::PostMessageW(
        $settings, 0x0100, [IntPtr]9, [IntPtr]0x000F0001)
    Start-Sleep -Milliseconds 250
    $info = New-Object GtaSubsUiTestNative+GUITHREADINFO
    $info.cbSize = [System.Runtime.InteropServices.Marshal]::SizeOf($info)
    Assert-True ([GtaSubsUiTestNative]::GetGUIThreadInfo($threadId, [ref]$info)) 'GetGUIThreadInfo failed'
    Assert-True ([GtaSubsUiTestNative]::IsChild($settings, $info.hwndFocus)) 'Tab did not move focus to a settings control'

    Click-Control $settings 137
    Start-Sleep -Milliseconds 250
    Assert-True ([GtaSubsUiTestNative]::IsWindowVisible(
        [GtaSubsUiTestNative]::GetDlgItem($settings, 100))) 'Sources tab did not show source controls'
    Assert-True (-not [GtaSubsUiTestNative]::IsWindowVisible(
        [GtaSubsUiTestNative]::GetDlgItem($settings, 104))) 'Sources tab left appearance controls visible'

    Set-Check $settings 100 $true
    Set-Check $settings 101 $false
    Set-Check $settings 102 $true
    Set-Check $settings 103 $false
    Set-Check $settings 107 $true

    Click-Control $settings 136
    Start-Sleep -Milliseconds 250
    Set-Check $settings 104 $true
    Set-Check $settings 105 $true
    Set-Check $settings 106 $true
    Click-Radio $settings 134
    Click-Radio $settings 133
    Set-Slider $settings 110 30
    Set-Slider $settings 111 920
    Set-Slider $settings 112 220
    Set-Slider $settings 113 4
    Set-Slider $settings 114 72
    Set-Slider $settings 115 8
    Set-Slider $settings 116 46
    Set-Slider $settings 117 88
    Start-Sleep -Milliseconds 350

    $screenshot = Join-Path $root 'build\screenshots\ui-interaction-preview.png'
    Save-Window $settings $screenshot

    $apply = [GtaSubsUiTestNative]::GetDlgItem($settings, 127)
    [void][GtaSubsUiTestNative]::SendMessageW(
        $apply, 0x00F5, [IntPtr]::Zero, [IntPtr]::Zero)
    Start-Sleep -Milliseconds 350

    $saved = Get-Content -LiteralPath $configPath -Raw | ConvertFrom-Json
    Assert-True ($saved.sources.radio -eq $true) 'Radio source was not saved'
    Assert-True ($saved.sources.music -eq $false) 'Music source was not saved'
    Assert-True ($saved.sources.npc -eq $true) 'NPC source was not saved'
    Assert-True ($saved.sources.police -eq $false) 'Police source was not saved'
    Assert-True ($saved.speechHooksEnabled -eq $true) 'Speech hooks setting was not saved'
    Assert-True ($saved.overlay.english -eq $true) 'English toggle was not saved'
    Assert-True ($saved.overlay.showChannelLabels -eq $true) 'Channel label toggle was not saved'
    Assert-True ($saved.overlay.bold -eq $true) 'Bold toggle was not saved'
    Assert-True ($saved.overlay.fontSize -eq 30) 'Font size was not saved'
    Assert-True ($saved.overlay.width -eq 920) 'Width was not saved'
    Assert-True ($saved.overlay.opacity -eq 220) 'Opacity was not saved'
    Assert-True ($saved.overlay.outlineWidth -eq 4) 'Outline width was not saved'
    Assert-True ($saved.overlay.englishScalePercent -eq 72) 'English scale was not saved'
    Assert-True ($saved.overlay.lineGap -eq 8) 'Line gap was not saved'
    Assert-True ($saved.overlay.sideVerticalPercent -eq 46) 'Side column height was not saved'
    Assert-True ($saved.overlay.verticalPercent -eq 88) 'Dialogue height was not saved'
    Assert-True ($saved.overlay.fontFamily -eq 'OPPO Sans') 'Font family was not saved'

    [void][GtaSubsUiTestNative]::PostMessageW(
        $settings, 0x0100, [IntPtr]0x1B, [IntPtr]::Zero)
    Start-Sleep -Milliseconds 300
    Assert-True (-not [GtaSubsUiTestNative]::IsWindowVisible($settings)) 'Escape did not hide settings'

    [void][GtaSubsUiTestNative]::PostMessageW(
        $overlay, 0x0312, [IntPtr]1001, [IntPtr]::Zero)
    Start-Sleep -Milliseconds 300
    foreach ($zoneWindow in $zoneWindows) {
        Assert-True (-not [GtaSubsUiTestNative]::IsWindowVisible($zoneWindow)) `
            'Caption hotkey did not hide every overlay zone'
    }
    [void][GtaSubsUiTestNative]::PostMessageW(
        $overlay, 0x0312, [IntPtr]1001, [IntPtr]::Zero)
    Start-Sleep -Milliseconds 300
    foreach ($zoneWindow in $zoneWindows) {
        Assert-True ([GtaSubsUiTestNative]::IsWindowVisible($zoneWindow)) `
            'Caption hotkey did not restore every overlay zone'
    }

    [void][GtaSubsUiTestNative]::PostMessageW(
        $overlay, 0x0312, [IntPtr]1002, [IntPtr]::Zero)
    Start-Sleep -Milliseconds 300
    Assert-True ([GtaSubsUiTestNative]::IsWindowVisible($settings)) 'Panel hotkey did not reopen settings'

    Write-Output 'UI behavior test passed.'
    Write-Output "Interaction preview: $screenshot"
}
finally {
    if ($overlay -ne [IntPtr]::Zero) {
        [void][GtaSubsUiTestNative]::PostMessageW(
            $overlay, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
    }
    Start-Sleep -Seconds 2
}
