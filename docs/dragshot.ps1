param(
  [string]$Exe = "D:\QtProject\NakedUI\build\dock_demo.exe",
  [string]$AppArgs = "",
  [string]$Out = "D:\QtProject\NakedUI\docs\images\drag-ghost.png",
  [int]$FromX = 1035,
  [int]$FromY = 78,
  [int]$ToX = 700,
  [int]$ToY = 420,
  [int]$WaitMs = 1800,
  [switch]$FullScreen
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing, System.Windows.Forms
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class D {
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L, T, R, B; }
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern void mouse_event(uint f, int dx, int dy, int d, IntPtr e);
  [DllImport("user32.dll")] public static extern int GetSystemMetrics(int i);
  [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern int GetWindowTextW(IntPtr h, System.Text.StringBuilder s, int n);
}
"@
[D]::SetProcessDPIAware() | Out-Null

$p = Start-Process -FilePath $Exe -ArgumentList $AppArgs -WorkingDirectory "D:\QtProject\NakedUI\build" -PassThru
Start-Sleep -Milliseconds $WaitMs
$p.Refresh()
$h = $p.MainWindowHandle
if ($h -eq [IntPtr]::Zero) { Write-Output "NO_WINDOW"; $p.Kill(); exit 1 }
$sb = New-Object System.Text.StringBuilder 260
[D]::GetWindowTextW($h, $sb, 260) | Out-Null
Write-Output ("TITLE " + $sb.ToString())
# 抢前台最多试 20 次，抢不到就别乱点（曾经把点击打进别的程序里）
$ok = $false
for ($i = 0; $i -lt 20; $i++) {
  [D]::SetForegroundWindow($h) | Out-Null
  Start-Sleep -Milliseconds 120
  if ([D]::GetForegroundWindow() -eq $h) { $ok = $true; break }
}
if (-not $ok) { Write-Output "NO_FOREGROUND"; $p.Kill(); exit 2 }
Start-Sleep -Milliseconds 300

$r = New-Object D+RECT
[D]::GetWindowRect($h, [ref]$r) | Out-Null
$sx = $r.L + $FromX; $sy = $r.T + $FromY
$ex = $r.L + $ToX;   $ey = $r.T + $ToY

# 按下，分步移动（程序按鼠标移动判拖拽阈值）
[D]::SetCursorPos($sx, $sy) | Out-Null
Start-Sleep -Milliseconds 120
[D]::mouse_event(0x0002, 0, 0, 0, [IntPtr]::Zero)   # LEFTDOWN
Start-Sleep -Milliseconds 80
for ($i = 1; $i -le 12; $i++) {
  $x = $sx + [int](($ex - $sx) * $i / 12.0)
  $y = $sy + [int](($ey - $sy) * $i / 12.0)
  [D]::SetCursorPos($x, $y) | Out-Null
  Start-Sleep -Milliseconds 45
}
Start-Sleep -Milliseconds 250

$w = $r.R - $r.L; $hh = $r.B - $r.T
if ($FullScreen) {
  # 全屏（虚拟桌面）截图：用来看跟手预览能不能真的跨出主窗边界
  # 虚拟桌面范围直接用 GetSystemMetrics，不依赖 WinForms（脚本在两套 PowerShell 下都要能跑）
  $vsL = [D]::GetSystemMetrics(76); $vsT = [D]::GetSystemMetrics(77)
  $w = [D]::GetSystemMetrics(78); $hh = [D]::GetSystemMetrics(79)
  Write-Output ("fullscreen {0}x{1} at {2},{3}" -f $w, $hh, $vsL, $vsT)
  $bmp = New-Object System.Drawing.Bitmap -ArgumentList $w, $hh
  $g = [System.Drawing.Graphics]::FromImage($bmp)
  $g.CopyFromScreen($vsL, $vsT, 0, 0, $bmp.Size)
} else {
  $bmp = New-Object System.Drawing.Bitmap $w, $hh
  $g = [System.Drawing.Graphics]::FromImage($bmp)
  $g.CopyFromScreen($r.L, $r.T, 0, 0, $bmp.Size)
}
$bmp.Save($Out, [System.Drawing.Imaging.ImageFormat]::Png)
$g.Dispose(); $bmp.Dispose()
Write-Output ("SAVED {0} {1}x{2}" -f $Out, $w, $hh)

[D]::mouse_event(0x0004, 0, 0, 0, [IntPtr]::Zero)   # LEFTUP
Start-Sleep -Milliseconds 300
$p.Kill()