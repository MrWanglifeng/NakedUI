param(
    [Parameter(Mandatory = $true)][string]$Exe,
    [Parameter(Mandatory = $true)][string]$Out,
    [int]$WaitMs = 1500,
    # 传给 exe 的命令行开关（验收时用来开某一种状态，例如 --demo-dock-skin）
    [string[]]$ExeArgs = @(),
    # 物理像素抓图（1:1）。默认抓图会被 DWM 按系统缩放投到逻辑像素上，
    # 在 125% 屏上得到的是 2048x1104 —— 那是整窗等比缩小，不是裁剪；
    # 要看窗口最右/最下那一条（例如底部 toast）才需要这个开关。
    [switch]$Physical
)

Add-Type -AssemblyName System.Drawing

if (-not ("WinCapture" -as [type])) {
    Add-Type @"
using System;
using System.Runtime.InteropServices;
public class WinCapture {
    [StructLayout(LayoutKind.Sequential)]
    public struct RECT { public int Left; public int Top; public int Right; public int Bottom; }
    [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr hWnd, IntPtr hdcBlt, uint nFlags);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr hWnd, out RECT lpRect);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr hWnd);
    [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr hWnd, int nCmdShow);
    [DllImport("user32.dll")] public static extern bool SetCursorPos(int X, int Y);
    [DllImport("user32.dll")] public static extern bool SetProcessDpiAwarenessContext(IntPtr value);
    [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr hWnd, out RECT lpRect);
    [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr hWnd, ref POINT lpPoint);
    [StructLayout(LayoutKind.Sequential)]
    public struct POINT { public int X; public int Y; }
}
"@
}

if ($Physical) {
    # PER_MONITOR_AWARE_V2：让 GetWindowRect / GetClientRect 返回物理像素，
    # PrintWindow 也就 1:1 拷，不再被系统按 125% 缩放成 2048x1104。
    [WinCapture]::SetProcessDpiAwarenessContext([IntPtr](-4)) | Out-Null
}

$proc = Start-Process -FilePath $Exe -ArgumentList $ExeArgs -PassThru
$deadline = (Get-Date).AddSeconds(20)
$hwnd = [IntPtr]::Zero
while ((Get-Date) -lt $deadline) {
    Start-Sleep -Milliseconds 200
    $proc.Refresh()
    if ($proc.HasExited) { break }
    if ($proc.MainWindowHandle -ne [IntPtr]::Zero) { $hwnd = $proc.MainWindowHandle; break }
}
if ($hwnd -eq [IntPtr]::Zero) {
    if (-not $proc.HasExited) { Stop-Process -Id $proc.Id -Force }
    throw "window not found"
}

# 光标挪到客户区外：否则它停在哪枚按钮上，那枚就带 hover 底色，像素回归每次都不一样
[WinCapture]::SetCursorPos(0, 0) | Out-Null
$proc.Refresh()
[WinCapture]::ShowWindow($hwnd, 3) | Out-Null
[WinCapture]::SetForegroundWindow($hwnd) | Out-Null
[WinCapture]::SetCursorPos(0, 0) | Out-Null
Start-Sleep -Milliseconds $WaitMs

$r = New-Object WinCapture+RECT
[WinCapture]::GetWindowRect($hwnd, [ref]$r) | Out-Null
$w = $r.Right - $r.Left
$h = $r.Bottom - $r.Top

$bmp = New-Object System.Drawing.Bitmap $w, $h
$gfx = [System.Drawing.Graphics]::FromImage($bmp)
$hdc = $gfx.GetHdc()
$ok = [WinCapture]::PrintWindow($hwnd, $hdc, 2)
$gfx.ReleaseHdc($hdc)
$gfx.Dispose()

$dir = Split-Path -Parent $Out
if ($dir -and -not (Test-Path $dir)) { New-Item -ItemType Directory -Path $dir -Force | Out-Null }

# 只保留客户区：窗口边框/圆角是 DWM 画的，颜色随系统强调色与激活态变
# （实测同一份代码、同一份 exe，边框色能在 243,243,243 和 245,241,246 之间飘），
# 那不是 NakedUI 画的像素，留在回归图里只会制造假差异。
$cr = New-Object WinCapture+RECT
[WinCapture]::GetClientRect($hwnd, [ref]$cr) | Out-Null
$pt = New-Object WinCapture+POINT
$pt.X = 0; $pt.Y = 0
[WinCapture]::ClientToScreen($hwnd, [ref]$pt) | Out-Null
$offX = $pt.X - $r.Left
$offY = $pt.Y - $r.Top
$cw = $cr.Right - $cr.Left
$ch = $cr.Bottom - $cr.Top

if ($cw -gt 0 -and $ch -gt 0 -and $offX -ge 0 -and $offY -ge 0 -and ($offX + $cw) -le $w -and ($offY + $ch) -le $h) {
    $client = $bmp.Clone((New-Object System.Drawing.Rectangle($offX, $offY, $cw, $ch)), $bmp.PixelFormat)
    $bmp.Dispose()
    $bmp = $client
} else {
    Write-Warning "客户区矩形异常，保存整窗图（off=${offX},${offY} client=${cw}x${ch} win=${w}x${h}）"
}

$bmp.Save($Out, [System.Drawing.Imaging.ImageFormat]::Png)
$outW = $bmp.Width
$outH = $bmp.Height
$bmp.Dispose()

Stop-Process -Id $proc.Id -Force
"PrintWindow=$ok size=${outW}x${outH} out=$Out"
