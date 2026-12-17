param(
    [Parameter(Mandatory = $true)]
    [string]$RunDirectory,
    [int]$HoldSeconds = 3,
    [string]$ScreenshotPath = '',
    [string]$SettingsScreenshotPath = '',
    [int]$SettingsTabCommandId = 0,
    [string]$SettingsTabScreenshotPath = ''
)

$ErrorActionPreference = 'Stop'
$RunDirectory = [System.IO.Path]::GetFullPath($RunDirectory)
$asi = Join-Path $RunDirectory 'gtasubs.asi'
$config = Join-Path $RunDirectory 'gtasubs.ini'
if (-not (Test-Path -LiteralPath $asi) -or -not (Test-Path -LiteralPath $config)) {
    throw "Run directory must contain gtasubs.asi and gtasubs.ini: $RunDirectory"
}
$configData = Get-Content -LiteralPath $config -Raw | ConvertFrom-Json
$expectOverlayVisible = $configData.overlay.demoMode -eq $true

Add-Type @"
using System;
using System.Runtime.InteropServices;
using System.Text;
public static class GtaSubsSmokeNative {
    public delegate bool EnumWindowsProc(IntPtr window, IntPtr parameter);
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }

    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    public static extern IntPtr LoadLibraryW(string path);

    [DllImport("user32.dll")]
    public static extern bool EnumWindows(EnumWindowsProc callback, IntPtr parameter);

    [DllImport("user32.dll")]
    public static extern uint GetWindowThreadProcessId(IntPtr window, out uint processId);

    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    public static extern int GetClassNameW(IntPtr window, StringBuilder className, int capacity);

    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    public static extern int GetWindowTextW(IntPtr window, StringBuilder title, int capacity);

    [DllImport("user32.dll")]
    public static extern bool IsWindowVisible(IntPtr window);

    [DllImport("user32.dll")]
    public static extern bool PostMessageW(IntPtr window, uint message, IntPtr wParam, IntPtr lParam);

    [DllImport("user32.dll")]
    public static extern bool GetWindowRect(IntPtr window, out RECT rect);

    [DllImport("user32.dll")]
    public static extern IntPtr GetDlgItem(IntPtr window, int id);

    [DllImport("user32.dll")]
    public static extern IntPtr SendMessageW(IntPtr window, uint message, IntPtr wParam, IntPtr lParam);

    public static IntPtr FindWindowForProcess(uint processId, string expectedClass) {
        IntPtr found = IntPtr.Zero;
        EnumWindows((window, _) => {
            uint owner;
            GetWindowThreadProcessId(window, out owner);
            if (owner != processId) return true;
            var className = new StringBuilder(256);
            GetClassNameW(window, className, className.Capacity);
            if (className.ToString() == expectedClass) {
                found = window;
                return false;
            }
            return true;
        }, IntPtr.Zero);
        return found;
    }
}
"@

$module = [GtaSubsSmokeNative]::LoadLibraryW($asi)
if ($module -eq [IntPtr]::Zero) {
    $errorCode = [System.Runtime.InteropServices.Marshal]::GetLastWin32Error()
    throw "LoadLibraryW failed with Windows error $errorCode"
}

function Save-WindowScreenshot([IntPtr]$Window, [string]$Path) {
    if (-not $Path) {
        return
    }
    Add-Type -AssemblyName System.Drawing
    $rect = New-Object GtaSubsSmokeNative+RECT
    [void][GtaSubsSmokeNative]::GetWindowRect($Window, [ref]$rect)
    $screenshotDirectory = Split-Path -Parent $Path
    if ($screenshotDirectory) {
        New-Item -ItemType Directory -Force -Path $screenshotDirectory | Out-Null
    }
    $bitmap = New-Object System.Drawing.Bitmap ($rect.Right - $rect.Left), ($rect.Bottom - $rect.Top)
    $graphics = [System.Drawing.Graphics]::FromImage($bitmap)
    $graphics.CopyFromScreen($rect.Left, $rect.Top, 0, 0, $bitmap.Size)
    $bitmap.Save($Path, [System.Drawing.Imaging.ImageFormat]::Png)
    $graphics.Dispose()
    $bitmap.Dispose()
    Write-Output "Window screenshot: $Path"
}

Start-Sleep -Seconds $HoldSeconds
$processId = [uint32]$PID
$window = [GtaSubsSmokeNative]::FindWindowForProcess($processId, 'GtaSubsNativeOverlay')
$settingsWindow = [GtaSubsSmokeNative]::FindWindowForProcess($processId, 'GtaSubsSettingsWindow')
$visible = $window -ne [IntPtr]::Zero -and [GtaSubsSmokeNative]::IsWindowVisible($window)
Write-Output "Overlay window: $window, visible: $visible"
Write-Output "Settings window: $settingsWindow, visible: $([GtaSubsSmokeNative]::IsWindowVisible($settingsWindow))"
if ($SettingsScreenshotPath -and $settingsWindow -ne [IntPtr]::Zero -and
    [GtaSubsSmokeNative]::IsWindowVisible($settingsWindow)) {
    Save-WindowScreenshot $settingsWindow $SettingsScreenshotPath
}
if ($SettingsTabCommandId -gt 0 -and $settingsWindow -ne [IntPtr]::Zero -and
    [GtaSubsSmokeNative]::IsWindowVisible($settingsWindow)) {
    [void][GtaSubsSmokeNative]::SendMessageW($settingsWindow, 0x0111, [IntPtr]$SettingsTabCommandId,
                                             [IntPtr]::Zero)
    Start-Sleep -Milliseconds 300
    if ($SettingsTabScreenshotPath) {
        Save-WindowScreenshot $settingsWindow $SettingsTabScreenshotPath
    }
}

if ($window -ne [IntPtr]::Zero -and $settingsWindow -ne [IntPtr]::Zero) {
    $settingsInitial = [GtaSubsSmokeNative]::IsWindowVisible($settingsWindow)
    [void][GtaSubsSmokeNative]::PostMessageW($window, 0x0312, [IntPtr]1002, [IntPtr]::Zero)
    Start-Sleep -Milliseconds 300
    $settingsToggled = [GtaSubsSmokeNative]::IsWindowVisible($settingsWindow) -ne $settingsInitial
    Write-Output "Settings toggled by toggle-panel hotkey: $settingsToggled"
    [void][GtaSubsSmokeNative]::PostMessageW($window, 0x0312, [IntPtr]1002, [IntPtr]::Zero)
    Start-Sleep -Milliseconds 200
    $settingsRestored = [GtaSubsSmokeNative]::IsWindowVisible($settingsWindow) -eq $settingsInitial

    [void][GtaSubsSmokeNative]::PostMessageW($window, 0x0312, [IntPtr]1001, [IntPtr]::Zero)
    Start-Sleep -Milliseconds 300
    $captionsHidden = -not [GtaSubsSmokeNative]::IsWindowVisible($window)
    Write-Output "Captions hidden by toggle-captions hotkey: $captionsHidden"
    [void][GtaSubsSmokeNative]::PostMessageW($window, 0x0312, [IntPtr]1001, [IntPtr]::Zero)
    Start-Sleep -Milliseconds 300

    if ($ScreenshotPath -and [GtaSubsSmokeNative]::IsWindowVisible($window)) {
        Save-WindowScreenshot $window $ScreenshotPath
    }

    $musicCheckbox = [GtaSubsSmokeNative]::GetDlgItem($settingsWindow, 101)
    if ($configData.sources.music -eq $true -and
        $configData.sources.radio -ne $true -and
        $configData.sources.npc -ne $true -and
        $configData.sources.police -ne $true) {
        $radioCheckbox = [GtaSubsSmokeNative]::GetDlgItem($settingsWindow, 100)
        [void][GtaSubsSmokeNative]::SendMessageW($radioCheckbox, 0x00F1, [IntPtr]1, [IntPtr]::Zero)
    }
    [void][GtaSubsSmokeNative]::SendMessageW($musicCheckbox, 0x00F1, [IntPtr]0, [IntPtr]::Zero)
    # SettingsWindow::ControlId::IdApply
    [void][GtaSubsSmokeNative]::SendMessageW($settingsWindow, 0x0111, [IntPtr]127, [IntPtr]::Zero)
    Start-Sleep -Milliseconds 500
    $saved = Get-Content -LiteralPath $config -Raw | ConvertFrom-Json
    Write-Output "Config apply saved music=$($saved.sources.music)"

    if (-not $settingsToggled -or -not $settingsRestored -or -not $captionsHidden) {
        throw 'Hotkey message smoke test failed.'
    }
    if ($saved.sources.music -ne $false) {
        throw 'Settings apply did not persist the music source change.'
    }
}

if ($window -ne [IntPtr]::Zero) {
    [void][GtaSubsSmokeNative]::PostMessageW($window, 0x0010, [IntPtr]::Zero, [IntPtr]::Zero)
}
Start-Sleep -Seconds 3

$log = Join-Path $RunDirectory 'gtasubs-data\logs\gtasubs-mod.log'
if (Test-Path -LiteralPath $log) {
    Write-Output '--- log tail ---'
    Get-Content -LiteralPath $log -Tail 30
}

if ($expectOverlayVisible -and -not $visible) {
    throw 'Overlay window was not visible during the smoke test.'
}

