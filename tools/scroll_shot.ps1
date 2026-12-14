# 滚动到底再截图：用于查看 gallery 里靠下的卡片（TableView 等）。
# 滚轮走真实输入（mouse_event），PostMessage 那套会被窗口过滤掉，别用。
param(
    [Parameter(Mandatory = $true)][string]$Exe,
    [Parameter(Mandatory = $true)][string]$Out,
    [int]$WheelTicks = 40,
    [int]$WaitMs = 1200
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
Add-Type @"
using System;
using System.Runtime.InteropServices;
public static class W {
    [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] public static extern void mouse_event(uint f, int dx, int dy, int d, IntPtr e);
    [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int n);
    [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr hdc, uint flags);
    public struct RECT { public int l, t, r, b; }
    public struct POINT { public int x, y; }
}
"@

$proc = Start-Process -FilePath $Exe -PassThru
for ($i = 0; $i -lt 60; $i++) {
    Start-Sleep -Milliseconds 100
    $proc.Refresh()
    if ($proc.MainWindowHandle -ne 0) { break }
}
if ($proc.MainWindowHandle -eq 0) { throw "主窗口没出现" }
$hwnd = $proc.MainWindowHandle
[W]::ShowWindow($hwnd, 3) | Out-Null
[W]::SetForegroundWindow($hwnd) | Out-Null
Start-Sleep -Milliseconds $WaitMs

$r = New-Object W+RECT
[W]::GetClientRect($hwnd, [ref]$r) | Out-Null
$p = New-Object W+POINT
[W]::ClientToScreen($hwnd, [ref]$p) | Out-Null
$cx = $p.x + ($r.r - $r.l) / 2
$cy = $p.y + [int](($r.b - $r.t) * 0.55)

# 先把光标停到内容区，再一格一格滚（WHEEL 一次 120）
[W]::SetCursorPos($cx, $cy) | Out-Null
Start-Sleep -Milliseconds 150
for ($i = 0; $i -lt $WheelTicks; $i++) {
    [W]::mouse_event(0x0800, 0, 0, -120, [IntPtr]::Zero)
    Start-Sleep -Milliseconds 30
}
Start-Sleep -Milliseconds 400
# 滚完把光标挪开，免得 hover 底进截图
[W]::SetCursorPos(0, 0) | Out-Null
Start-Sleep -Milliseconds 300

$w = $r.r - $r.l
$h = $r.b - $r.t
$bmp = New-Object System.Drawing.Bitmap $w, $h
$g = [System.Drawing.Graphics]::FromImage($bmp)
$hdc = $g.GetHdc()
$ok = [W]::PrintWindow($hwnd, $hdc, 2)
$g.ReleaseHdc($hdc)
$g.Dispose()
if (-not $ok) { Write-Warning "PrintWindow 返回 false，图可能是黑的" }
$bmp.Save($Out, [System.Drawing.Imaging.ImageFormat]::Png)
$bmp.Dispose()
$proc.Kill()
"PrintWindow=$ok size=${w}x${h} out=$Out"
