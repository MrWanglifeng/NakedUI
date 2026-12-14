param(
    [switch]$Update,
    [switch]$NoAnim,
    # 顶部跳过行数：客户区最上面几行仍是 DWM 画的窗口圆角/激活高光，
    # 同一份 exe 也能在 243,243,243 和 245,241,246 之间飘，不算 NakedUI 的像素。
    [int]$SkipTop = 6,
    [string]$Name = "commandgroup",
    [string]$Exe = "D:\QtProject\NakedUI\build\commandgroup_demo.exe"
)

# NakedUI 像素回归：跑示例 → 最大化截图 → 与 docs/shots/<Name>-baseline.png 逐像素比对。
#   -Update  : 把当前截图存成新基准
#   -NoAnim  : 关掉动效总闸门（NAKEDUI_NO_ANIM=1），带动画的界面才能做基准
#   无参数   : 比对，打印差异像素数与占比，完全一致时输出 RESULT: IDENTICAL
# 截图一律走 -Physical（1:1 物理像素，2560x1380），默认抓图是整窗按 DPI 缩小过的
# 2048x1104，拍不到窗口最右/最下那一条。
$root = Split-Path -Parent $PSScriptRoot
$base = Join-Path $root "docs\shots\$Name-baseline.png"
$cur = Join-Path $root "docs\shots\$Name-current.png"

if (-not (Test-Path $Exe)) { throw "exe not found: $Exe" }

if ($NoAnim) { $env:NAKEDUI_NO_ANIM = "1" }
else { Remove-Item Env:NAKEDUI_NO_ANIM -ErrorAction SilentlyContinue }

& (Join-Path $PSScriptRoot "shot.ps1") -Exe $Exe -Out $cur -Physical | Out-Null
if (-not (Test-Path $cur)) { throw "screenshot failed" }

Add-Type -AssemblyName System.Drawing

if ($Update) {
    Copy-Item $cur $base -Force
    "RESULT: BASELINE UPDATED  $base"
    exit 0
}

if (-not (Test-Path $base)) { throw "baseline missing: $base  (run with -Update first)" }

$a = [System.Drawing.Bitmap]::FromFile($base)
$b = [System.Drawing.Bitmap]::FromFile($cur)

if ($a.Width -ne $b.Width -or $a.Height -ne $b.Height) {
    "RESULT: SIZE MISMATCH  baseline=$($a.Width)x$($a.Height) current=$($b.Width)x$($b.Height)"
    $a.Dispose(); $b.Dispose()
    exit 1
}

$rect = New-Object System.Drawing.Rectangle 0, 0, $a.Width, $a.Height
$da = $a.LockBits($rect, [System.Drawing.Imaging.ImageLockMode]::ReadOnly, [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
$db = $b.LockBits($rect, [System.Drawing.Imaging.ImageLockMode]::ReadOnly, [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
$bw = $a.Width
$bh = $a.Height
$stride = [Math]::Abs($da.Stride)
$len = $stride * $bh
$ba = New-Object byte[] $len
$bb = New-Object byte[] $len
[System.Runtime.InteropServices.Marshal]::Copy($da.Scan0, $ba, 0, $len)
[System.Runtime.InteropServices.Marshal]::Copy($db.Scan0, $bb, 0, $len)
$a.UnlockBits($da)
$b.UnlockBits($db)
$a.Dispose(); $b.Dispose()

$diff = 0
$total = 0
$startRow = [Math]::Max(0, $SkipTop)
for ($row = $startRow; $row -lt $bh; $row++) {
    $rowOff = $row * $stride
    for ($col = 0; $col -lt $bw; $col++) {
        $i = $rowOff + $col * 4
        $total++
        if ($ba[$i] -ne $bb[$i] -or $ba[$i + 1] -ne $bb[$i + 1] -or $ba[$i + 2] -ne $bb[$i + 2]) { $diff++ }
    }
}
if ($diff -eq 0) {
    "RESULT: IDENTICAL  pixels=$total  $cur"
    exit 0
}
$pct = [Math]::Round(100.0 * $diff / $total, 4)
"RESULT: DIFF  pixels=$diff / $total = $pct%  $cur"
exit 1
