Add-Type -AssemblyName System.Drawing
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class M {
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L, T, R, B; }
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern void mouse_event(uint f, int dx, int dy, int d, IntPtr e);
}
"@
[M]::SetProcessDPIAware() | Out-Null
$p = Start-Process -FilePath "D:\QtProject\NakedUI\build\dock_demo.exe" -ArgumentList "--demo-plain" -WorkingDirectory "D:\QtProject\NakedUI\build" -PassThru
Start-Sleep -Milliseconds 2500
$p.Refresh(); $h = $p.MainWindowHandle
[M]::SetForegroundWindow($h) | Out-Null
Start-Sleep -Milliseconds 400
$r = New-Object M+RECT; [M]::GetWindowRect($h, [ref]$r) | Out-Null
"sx=$($r.L) sy=$($r.T) w=$($r.R-$r.L)"
$sx = $r.L + 1050; $sy = $r.T + 78
$ex = $r.L + 2600; $ey = $r.T + 900
[M]::SetCursorPos($sx,$sy) | Out-Null; Start-Sleep -Milliseconds 150
[M]::mouse_event(0x0002,0,0,0,[IntPtr]::Zero); Start-Sleep -Milliseconds 100
for($i=1;$i -le 14;$i++){ [M]::SetCursorPos(($sx + [int](($ex-$sx)*$i/14.0)), ($sy + [int](($ey-$sy)*$i/14.0))) | Out-Null; Start-Sleep -Milliseconds 45 }
Start-Sleep -Milliseconds 300
"before-up alive=$(-not $p.HasExited)"
[M]::mouse_event(0x0004,0,0,0,[IntPtr]::Zero)
Start-Sleep -Milliseconds 1200
if($p.HasExited){ "EXITED code=$($p.ExitCode)" } else { "still alive -> kill"; $p.Kill() }
