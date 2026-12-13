param(
  [string]$Exe = "D:\QtProject\NakedUI\build\dock_demo.exe",
  [string]$AppArgs = "--demo-plain",
  [int]$FromX = 1035, [int]$FromY = 78,
  [int]$ToX = 700,   [int]$ToY = 330,
  [int]$WaitMs = 2000
)
$ErrorActionPreference = 'Stop'
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class DD {
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L, T, R, B; }
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern void mouse_event(uint f, int dx, int dy, int d, IntPtr e);
}
"@
[DD]::SetProcessDPIAware() | Out-Null
$log = Join-Path $env:TEMP "nui_drag.log"
if (Test-Path $log) { Remove-Item $log -Force }
$p = Start-Process -FilePath $Exe -ArgumentList $AppArgs -WorkingDirectory "D:\QtProject\NakedUI\build" -PassThru -RedirectStandardError $log
Start-Sleep -Milliseconds $WaitMs
$p.Refresh()
$h = $p.MainWindowHandle
if ($h -eq [IntPtr]::Zero) { "NO_WINDOW"; $p.Kill(); exit 1 }
[DD]::SetForegroundWindow($h) | Out-Null
Start-Sleep -Milliseconds 400
$r = New-Object DD+RECT
[DD]::GetWindowRect($h, [ref]$r) | Out-Null
$sx = $r.L + $FromX; $sy = $r.T + $FromY
$ex = $r.L + $ToX;   $ey = $r.T + $ToY
[DD]::SetCursorPos($sx, $sy) | Out-Null
Start-Sleep -Milliseconds 120
[DD]::mouse_event(0x0002, 0, 0, 0, [IntPtr]::Zero)
Start-Sleep -Milliseconds 80
for ($i = 1; $i -le 12; $i++) {
  [DD]::SetCursorPos(($sx + [int](($ex - $sx) * $i / 12.0)), ($sy + [int](($ey - $sy) * $i / 12.0))) | Out-Null
  Start-Sleep -Milliseconds 45
}
Start-Sleep -Milliseconds 200
[DD]::mouse_event(0x0004, 0, 0, 0, [IntPtr]::Zero)
Start-Sleep -Milliseconds 400
$alive = -not $p.HasExited
"alive=$alive"
if ($alive) { $p.Kill() }
Start-Sleep -Milliseconds 200
if (Test-Path $log) { Get-Content $log | Select-Object -First 40 }