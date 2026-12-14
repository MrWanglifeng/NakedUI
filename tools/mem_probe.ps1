# 内存平稳性探针：长时间空转（demo 自带每帧重绘 + 周期性动效）下采样工作集，
# 用来确认动画对象池没有"每帧 new 不回收"式的泄漏。
# 用法：pwsh -File tools\mem_probe.ps1 -Exe build\commandgroup_demo.exe [-Seconds 20]
param(
    [Parameter(Mandatory = $true)][string]$Exe,
    [int]$Seconds = 20
)

$p = Start-Process -FilePath $Exe -PassThru
Start-Sleep -Milliseconds 1500
$samples = @()
for ($i = 0; $i -lt $Seconds; $i += 2) {
    Start-Sleep -Seconds 2
    try {
        $p.Refresh()
        $mb = [math]::Round($p.PrivateMemorySize64 / 1MB, 1)
        $samples += $mb
        "t+{0,2}s  private={1} MB  handles={2}" -f ($i + 2), $mb, $p.HandleCount
    } catch { break }
}
if ($samples.Count -ge 2) {
    $delta = $samples[-1] - $samples[0]
    "DELTA = {0:N1} MB over {1}s  ({2})" -f $delta, $Seconds, $(if ([math]::Abs($delta) -lt 3) { "STABLE" } else { "CHECK" })
}
if (-not $p.HasExited) { $p.Kill() }
