<#
.SYNOPSIS
  Live-keyboard check for M4a without a human: plays the game with injected key presses (spec M4a section 1, criterion 3).

.DESCRIPTION
  Starts jsrf.exe with LIVE input (no --input-script) and a visible window, brings the window to the foreground and
  taps Enter (the keyboard's START) every 1.7 s from 25 s into the run until the log shows the New Game load (the
  g_park BGM open), then taps Z (the keyboard's A) about once a second. The keys are real keyboard input (SendInput
  with a virtual key and a scan code), so they reach SDL through the window's message loop exactly as typed keys do.
  A key is sent only while the jsrf window is the foreground window, so only the Alt tap that requests focus can reach
  another window; if the window cannot be brought to the foreground the tap is skipped and counted.

  The game's log and the --record file show what the game read. The script does not evaluate them; check by hand that
  the log has the lines `input: source live`, `input: port 0 connected`, then the g_park.adx open and the Partition5
  first reads of mssn0101.bin and Stg00_.bin in that order (the same marker as tests/integration/test_input.cpp),
  and a recording with START and A changes.

  The machine must be otherwise idle and unlocked, and the window must be allowed to take focus. Outputs go to the
  temp folder; delete them afterwards. Game frames saved with -ProbeDir show the game's art: keep them out of the
  repository (AGENTS rule 3).
#>
param(
    [Parameter(Mandatory = $true)][string]$Xbe,
    [string]$HostExe = (Join-Path $PSScriptRoot "..\build\win-x86-debug\host\jsrf.exe"),
    [string]$Log = (Join-Path $env:TEMP "jsrf_live_keys.log"),
    [string]$Record = (Join-Path $env:TEMP "jsrf_live_keys_recording.txt"),
    [string]$ProbeDir = "",          # optional existing folder for probed frames (outside the repository)
    [string]$ProbeFrames = "3300,3700",
    [int]$RunFor = 75                # seconds; the stage load comes at about 42 s, so 75 leaves time for the A taps
)

$VK_RETURN = 0x0D   # keyboard START (README, Input)
$VK_Z = 0x5A        # keyboard A

Add-Type -TypeDefinition @"
using System;
using System.Runtime.InteropServices;

public static class KeyInjector {
    [DllImport("user32.dll")] static extern uint SendInput(uint count, INPUT[] inputs, int size);
    [DllImport("user32.dll")] static extern uint MapVirtualKey(uint code, uint type);
    [DllImport("user32.dll")] static extern bool SetForegroundWindow(IntPtr window);
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] static extern bool ShowWindow(IntPtr window, int command);
    [DllImport("user32.dll")] static extern void keybd_event(byte vk, byte scan, uint flags, UIntPtr extra);

    // INPUT as Win32 lays it out (40 bytes on x64): a type, then a union of mouse, keyboard and hardware input. Only the
    // keyboard member is used; the mouse-sized member keeps the union as large as Win32 expects.
    [StructLayout(LayoutKind.Sequential)] struct KEYBDINPUT { public ushort vk, scan; public uint flags, time; public IntPtr extra; }
    [StructLayout(LayoutKind.Sequential)] struct MOUSE_SIZED { public int a, b; public uint c, d, e; public IntPtr f; }
    [StructLayout(LayoutKind.Explicit)] struct INPUT_UNION { [FieldOffset(0)] public KEYBDINPUT keyboard; [FieldOffset(0)] public MOUSE_SIZED mouse; }
    [StructLayout(LayoutKind.Sequential)] struct INPUT { public uint type; public INPUT_UNION union; }

    const uint INPUT_KEYBOARD = 1, KEYEVENTF_KEYUP = 2, MAPVK_VK_TO_VSC = 0;
    const byte VK_MENU = 0x12;   // Alt
    const int SW_RESTORE = 9;

    // The scan code matters: SDL derives the key's scancode from it.
    public static void Key(ushort vk, bool up) {
        INPUT input = new INPUT();
        input.type = INPUT_KEYBOARD;
        input.union.keyboard.vk = vk;
        input.union.keyboard.scan = (ushort)MapVirtualKey(vk, MAPVK_VK_TO_VSC);
        input.union.keyboard.flags = up ? KEYEVENTF_KEYUP : 0u;
        SendInput(1, new INPUT[] { input }, Marshal.SizeOf(typeof(INPUT)));
    }

    // Windows refuses SetForegroundWindow from a process that is not in the foreground; a tap of Alt first lets it
    // through. Returns whether the window is the foreground window afterwards.
    public static bool Focus(IntPtr window) {
        keybd_event(VK_MENU, 0, 0, UIntPtr.Zero);
        keybd_event(VK_MENU, 0, KEYEVENTF_KEYUP, UIntPtr.Zero);
        ShowWindow(window, SW_RESTORE);
        SetForegroundWindow(window);
        return GetForegroundWindow() == window;
    }
}
"@

Remove-Item $Log, $Record -ErrorAction SilentlyContinue
$userdata = Join-Path $env:TEMP ("jsrf_ud_" + [guid]::NewGuid())   # fresh: the guest keeps its cache table there
$arguments = @("--xbe", "`"$Xbe`"", "--userdata", "`"$userdata`"", "--run-for", "$RunFor", "--log", "`"$Log`"",
               "--record", "`"$Record`"")
if ($ProbeDir -ne "") { $arguments += @("--probe-dir", "`"$ProbeDir`"", "--probe-frames", $ProbeFrames) }
$game = Start-Process -FilePath $HostExe -ArgumentList $arguments -PassThru
$started = Get-Date
function Seconds-Running { ((Get-Date) - $started).TotalSeconds }

# The window: SDL creates it before the game starts.
$window = [IntPtr]::Zero
while ($window -eq [IntPtr]::Zero -and -not $game.HasExited -and (Seconds-Running) -lt 30) {
    $game.Refresh()
    $window = $game.MainWindowHandle
    Start-Sleep -Milliseconds 200
}
"window handle $window after $([int](Seconds-Running)) s, title `"$($game.MainWindowTitle)`""

# The log can be read while the game writes it.
function Log-Text {
    try {
        $stream = [System.IO.File]::Open($Log, 'Open', 'Read', 'ReadWrite')
        $reader = New-Object System.IO.StreamReader($stream)
        $text = $reader.ReadToEnd()
        $reader.Close()
        $text
    } catch { "" }
}

$tapsSent = 0
$tapsSkipped = 0
function Tap([int]$virtualKey) {
    if ([KeyInjector]::GetForegroundWindow() -ne $window -and -not [KeyInjector]::Focus($window)) {
        $script:tapsSkipped++
        return
    }
    [KeyInjector]::Key([uint16]$virtualKey, $false)
    Start-Sleep -Milliseconds 150   # long enough for the game to poll the key as held
    [KeyInjector]::Key([uint16]$virtualKey, $true)
    $script:tapsSent++
}

$stageOpened = $false
while (-not $game.HasExited -and (Seconds-Running) -lt ($RunFor + 3)) {
    $now = Seconds-Running
    if ($now -ge 25 -and -not $stageOpened) {
        if ((Log-Text) -match 'g_park') {
            $stageOpened = $true
            "g_park BGM opened by $([int]$now) s: New Game started"
        } else {
            Tap $VK_RETURN                        # START: skips the logos, opens the menu, picks New Game
            Start-Sleep -Milliseconds 1550
            continue
        }
    }
    if ($stageOpened -and $now -lt ($RunFor - 4)) {
        Tap $VK_Z                                 # A: advances the garage talk text
        Start-Sleep -Milliseconds 850
        continue
    }
    Start-Sleep -Milliseconds 300
}
$game.WaitForExit(30000) | Out-Null
"exit code $($game.ExitCode); key taps sent $tapsSent, skipped for lack of focus $tapsSkipped"
Remove-Item -Recurse -Force $userdata -ErrorAction SilentlyContinue
"log: $Log"
"recording: $Record"
