# CK static plan: one SimTool (strip build copy) replaying the four public-test server journals once per BMMO_CK_PLAN
# mode, pinned, journals written; prints wall / CPU time, the summary and (mode 2) the plan's self-check line.
param([string]$Tag = 'p1', [int]$Cpu = 15, [string[]]$Modes = @('0', '1'), [string]$Exe = 'D:\repos\ck-engine-perf\strip_plan\BallanceMMOSimTool.exe',
      [string[]]$Sessions = @('session_2_level7_20261108123101', 'session_1_level8_20261108124602', 'session_2_level13_20261108143350', 'session_1_level6_20261108121950'),
      [string]$Extra = '')
$W = 'D:\repos\ck-engine-perf'
if (-not ('Cyc' -as [type])) { Add-Type -TypeDefinition 'using System; using System.Runtime.InteropServices; public static class Cyc { [DllImport("kernel32.dll")] public static extern bool QueryProcessCycleTime(IntPtr h, out ulong c); }' }
New-Item -ItemType Directory -Force "$W\plan" | Out-Null
foreach ($s in $Sessions) {
  foreach ($m in $Modes) {
    $out = "$W\plan\${Tag}_m${m}_$s"
    $env:BMMO_CK_PLAN = $m
    $sw = [Diagnostics.Stopwatch]::StartNew()
    $p = Start-Process -FilePath $Exe -ArgumentList "--root C:\Users\USERNAME\Desktop\Ballance-Agent --replay-session D:\repos\bmmo-pubtest1\sessions\$s\server.bmjs --write-journal $out.bmjs --report-every 50000 $Extra" `
         -WorkingDirectory $W -NoNewWindow -PassThru -RedirectStandardOutput "$out.out" -RedirectStandardError "$out.err"
    $null = $p.Handle
    try { $p.ProcessorAffinity = [IntPtr](1 -shl $Cpu); $p.PriorityClass = 'High' } catch { }
    $p.WaitForExit()
    $cpu = [int]$p.TotalProcessorTime.TotalMilliseconds
    $cyc = [uint64]0; [void][Cyc]::QueryProcessCycleTime($p.Handle, [ref]$cyc); $gcyc = [math]::Round($cyc / 1e9, 2)
    $sum = (Select-String -Path "$out.out" -Pattern '^summary' | Select-Object -First 1).Line
    $chk = (Select-String -Path "$out.err" -Pattern '^ck plan' | Select-Object -First 1).Line
    "$Tag m$m $s wall_ms=$($sw.ElapsedMilliseconds) cpu_ms=$cpu gcyc=$gcyc $sum $chk"
  }
}
Remove-Item Env:BMMO_CK_PLAN
