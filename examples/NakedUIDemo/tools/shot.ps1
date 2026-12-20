# 截图小工具：以 DPI 感知方式启动示例、置前、用 PrintWindow 抓整窗。
# 用法： .\tools\shot.ps1 -Tab 0 -Out D:\QtProject\NakedUIDemo\shot-form.png
param(
    [int]$Tab = 0,
    [string]$Out = "D:\QtProject\NakedUIDemo\shot.png",
    [int]$Wheel = 0,
    [int]$Scroll = -1
)

Add-Type @"
using System;
using System.Runtime.InteropServices;
public class ShotApi {
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L,T,R,B; }
  [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr ctx);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int cx, int cy, uint flags);
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr hdc, uint flags);
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern void mouse_event(uint flags, int dx, int dy, int data, UIntPtr extra);
}
"@
[ShotApi]::SetProcessDpiAwarenessContext([IntPtr](-4)) | Out-Null

Get-Process nakedui_demo -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 400

$env:NAKEDUI_DEMO_TAB = "$Tab"
if ($Scroll -ge 0) { $env:NAKEDUI_DEMO_SCROLL = "$Scroll" } else { Remove-Item Env:\NAKEDUI_DEMO_SCROLL -ErrorAction SilentlyContinue }
$proc = Start-Process "D:\QtProject\NakedUIDemo\build\nakedui_demo.exe" -PassThru
Start-Sleep -Seconds 2
$h = $proc.MainWindowHandle
[ShotApi]::SetWindowPos($h, [IntPtr](-1), 0, 0, 0, 0, 0x0001 -bor 0x0002 -bor 0x0040) | Out-Null
Start-Sleep -Milliseconds 900

$r = New-Object ShotApi+RECT
[ShotApi]::GetWindowRect($h, [ref]$r) | Out-Null
$w = $r.R - $r.L
$ht = $r.B - $r.T

if ($Wheel -ne 0) {
    [ShotApi]::SetCursorPos($r.L + [int]($w / 2), $r.T + [int]($ht / 2)) | Out-Null
    Start-Sleep -Milliseconds 200
    $notches = [Math]::Abs($Wheel)
    $delta = if ($Wheel -gt 0) { -120 } else { 120 }
    for ($i = 0; $i -lt $notches; $i++) {
        [ShotApi]::mouse_event(0x0800, 0, 0, $delta, [UIntPtr]::Zero)
        Start-Sleep -Milliseconds 30
    }
    Start-Sleep -Milliseconds 600
}

Add-Type -AssemblyName System.Drawing
[ShotApi]::SetCursorPos(4, 4) | Out-Null   # 把鼠标挪开，免得 hover 出的 tooltip 盖住内容
Start-Sleep -Milliseconds 250
$bmp = New-Object System.Drawing.Bitmap $w, $ht
$g = [System.Drawing.Graphics]::FromImage($bmp)
$hdc = $g.GetHdc()
[ShotApi]::PrintWindow($h, $hdc, 2) | Out-Null
$g.ReleaseHdc($hdc)
$g.Dispose()
$bmp.Save($Out)
$bmp.Dispose()

"$Out  ${w}x${ht}"
