param([int]$Rounds = 3)
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class N {
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L, T, R, B; }
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern void mouse_event(uint f, int dx, int dy, int d, IntPtr e);
}
"@
[N]::SetProcessDPIAware() | Out-Null
$p = Start-Process -FilePath "D:\QtProject\NakedUI\build\dock_demo.exe" -ArgumentList "--demo-plain" -WorkingDirectory "D:\QtProject\NakedUI\build" -PassThru
Start-Sleep -Milliseconds 2500
$p.Refresh(); $h = $p.MainWindowHandle
[N]::SetForegroundWindow($h) | Out-Null
Start-Sleep -Milliseconds 400
$r = New-Object N+RECT; [N]::GetWindowRect($h, [ref]$r) | Out-Null

function DragTo([int]$fx, [int]$fy, [int]$tx, [int]$ty) {
  $sx = $r.L + $fx; $sy = $r.T + $fy
  $ex = $r.L + $tx; $ey = $r.T + $ty
  [N]::SetCursorPos($sx,$sy) | Out-Null; Start-Sleep -Milliseconds 150
  [N]::mouse_event(0x0002,0,0,0,[IntPtr]::Zero); Start-Sleep -Milliseconds 100
  for($i=1;$i -le 14;$i++){ [N]::SetCursorPos(($sx + [int](($ex-$sx)*$i/14.0)), ($sy + [int](($ey-$sy)*$i/14.0))) | Out-Null; Start-Sleep -Milliseconds 45 }
  Start-Sleep -Milliseconds 250
  [N]::mouse_event(0x0004,0,0,0,[IntPtr]::Zero)
  Start-Sleep -Milliseconds 900
}

# 第一轮：属性 -> 项目；第二轮：把刚才那块再拖回右边；第三轮：项目 -> 中央
DragTo 1050 78 240 300
"after drag1 alive=$(-not $p.HasExited)"
if(-not $p.HasExited){ DragTo 240 300 1050 300; "after drag2 alive=$(-not $p.HasExited)" }
if(-not $p.HasExited){ DragTo 1050 300 700 300; "after drag3 alive=$(-not $p.HasExited)" }
if($p.HasExited){ "EXITED code=$($p.ExitCode)" } else { "all alive -> kill"; $p.Kill() }