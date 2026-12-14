# 粗略量一下空转 4 秒的 CPU 时间：用来对比"每帧全树 DFS"和"动画登记表"的开销。
# 用法：pwsh -File tools\cpu_probe.ps1 -Exe build\commandgroup_demo.exe [-NoAnim] [-Seconds 4]
param(
    [Parameter(Mandatory = $true)][string]$Exe,
    [switch]$NoAnim,
    [int]$Seconds = 4
)

if ($NoAnim) { $env:NAKEDUI_NO_ANIM = '1' } else { Remove-Item Env:NAKEDUI_NO_ANIM -ErrorAction SilentlyContinue }

$p = Start-Process -FilePath $Exe -PassThru
Start-Sleep -Milliseconds 1200          # 等它把窗口和首帧建起来
try { $p.Refresh(); $t0 = $p.TotalProcessorTime.TotalMilliseconds } catch { $t0 = 0 }
Start-Sleep -Seconds $Seconds
try { $p.Refresh(); $t1 = $p.TotalProcessorTime.TotalMilliseconds } catch { $t1 = 0 }
$alive = -not $p.HasExited
if ($alive) { $p.Kill() }
"CPU over ${Seconds}s: {0:N0} ms  (alive=$alive, NoAnim=$($NoAnim.IsPresent))" -f ($t1 - $t0)
