# 浮窗拖回主容器：拖浮窗的页签带，松手在主窗口里，验证它会停靠回去且不崩。
#   powershell -NoProfile -ExecutionPolicy Bypass -File docs\floatback.ps1 [-Shot out.png]
param(
  [string]$AppArgs = "--demo-float",
  [int]$ToX = 20, [int]$ToY = 500,
  [string]$Shot = ""
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
Add-Type @"
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
public class F {
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L, T, R, B; }
  public delegate bool EnumProc(IntPtr h, IntPtr p);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern void mouse_event(uint f, int dx, int dy, int d, IntPtr e);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr p);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
  public static List<IntPtr> TopWindows(uint pid) {
    var list = new List<IntPtr>();
    EnumWindows((h, p) => { uint id; GetWindowThreadProcessId(h, out id); if (id == pid && IsWindowVisible(h)) list.Add(h); return true; }, IntPtr.Zero);
    return list;
  }
}
"@
[F]::SetProcessDPIAware() | Out-Null

$p = Start-Process -FilePath "D:\QtProject\NakedUI\build\dock_demo.exe" -ArgumentList $AppArgs -WorkingDirectory "D:\QtProject\NakedUI\build" -PassThru
Start-Sleep -Milliseconds 2600
$p.Refresh()
# 主窗口 = 本进程里面积最大的可见顶层窗（MainWindowHandle 有时会挑到浮窗/提示窗）
$main = New-Object F+RECT
$h = [IntPtr]::Zero
$best = 0
$wins = [F]::TopWindows([uint32]$p.Id)
foreach ($w in $wins) {
  $r = New-Object F+RECT; [F]::GetWindowRect($w, [ref]$r) | Out-Null
  $a = ($r.R - $r.L) * ($r.B - $r.T)
  if ($a -gt $best) { $best = $a; $h = $w; $main = $r }
}
if ($h -eq [IntPtr]::Zero) { "NO_WINDOW"; $p.Kill(); exit 1 }
[F]::SetForegroundWindow($h) | Out-Null
Start-Sleep -Milliseconds 400

$float = [IntPtr]::Zero; $fr = New-Object F+RECT
foreach ($w in $wins) {
  if ($w -eq $h) { continue }
  $r = New-Object F+RECT; [F]::GetWindowRect($w, [ref]$r) | Out-Null
  if (($r.R - $r.L) -gt 200 -and ($r.B - $r.T) -gt 150) { $float = $w; $fr = $r; break }
}
if ($float -eq [IntPtr]::Zero) { "NO_FLOAT_WINDOW"; $p.Kill(); exit 1 }
"main=$($main.L),$($main.T) float=$($fr.L),$($fr.T) $($fr.R-$fr.L)x$($fr.B-$fr.T)"

# 抓浮窗的页签带（标题条左上角往里一点）
$sx = $fr.L + 40; $sy = $fr.T + 20
$ex = $main.L + $ToX; $ey = $main.T + $ToY
[F]::SetCursorPos($sx, $sy) | Out-Null; Start-Sleep -Milliseconds 150
[F]::mouse_event(0x0002, 0, 0, 0, [IntPtr]::Zero); Start-Sleep -Milliseconds 120
for ($i = 1; $i -le 16; $i++) {
  [F]::SetCursorPos(($sx + [int](($ex - $sx) * $i / 16.0)), ($sy + [int](($ey - $sy) * $i / 16.0))) | Out-Null
  Start-Sleep -Milliseconds 45
}
Start-Sleep -Milliseconds 250
"before-up alive=$(-not $p.HasExited)"
[F]::mouse_event(0x0004, 0, 0, 0, [IntPtr]::Zero)
Start-Sleep -Milliseconds 1200
if ($p.HasExited) {
  "EXITED code=$($p.ExitCode)"
} else {
  "still alive -> kill"
  if ($Shot -ne "") {
    $bmp = New-Object System.Drawing.Bitmap ($main.R - $main.L), ($main.B - $main.T)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.CopyFromScreen($main.L, $main.T, 0, 0, $bmp.Size)
    $bmp.Save($Shot, [System.Drawing.Imaging.ImageFormat]::Png)
    $g.Dispose(); $bmp.Dispose()
    "SAVED $Shot"
  }
  $p.Kill()
}