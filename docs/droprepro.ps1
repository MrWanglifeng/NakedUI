param(
  [int]$FromX = 1050, [int]$FromY = 78,
  [int]$ToX = 240, [int]$ToY = 300,
  [string]$Shot = ""
)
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
$sx = $r.L + $FromX; $sy = $r.T + $FromY
$ex = $r.L + $ToX;   $ey = $r.T + $ToY
"drag -> $ToX,$ToY"
[M]::SetCursorPos($sx,$sy) | Out-Null; Start-Sleep -Milliseconds 150
[M]::mouse_event(0x0002,0,0,0,[IntPtr]::Zero); Start-Sleep -Milliseconds 100
for($i=1;$i -le 14;$i++){ [M]::SetCursorPos(($sx + [int](($ex-$sx)*$i/14.0)), ($sy + [int](($ey-$sy)*$i/14.0))) | Out-Null; Start-Sleep -Milliseconds 45 }
Start-Sleep -Milliseconds 300
"before-up alive=$(-not $p.HasExited)"
[M]::mouse_event(0x0004,0,0,0,[IntPtr]::Zero)
Start-Sleep -Milliseconds 1200
if($p.HasExited){ "EXITED code=$($p.ExitCode)" } else {
  if ($Shot -ne "") {
    Add-Type -AssemblyName System.Drawing
    $bmp = New-Object System.Drawing.Bitmap ($r.R-$r.L), ($r.B-$r.T)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.CopyFromScreen($r.L, $r.T, 0, 0, $bmp.Size)
    $full = [System.IO.Path]::GetFullPath($Shot)
    $bmp.Save($full, [System.Drawing.Imaging.ImageFormat]::Png)
    $g.Dispose(); $bmp.Dispose(); "SAVED $full"
  }
  "still alive -> kill"; $p.Kill() }