# A/B: strip_before vs strip_after SimTool, four public-test server journals, pinned to one P-core, journals written.
param([string]$Tag = 'r1', [int]$Cpu = 4, [string[]]$Builds = @('before', 'after'))
$W = 'D:\repos\ck-engine-perf'
$S = @('session_2_level7_20261108123101', 'session_1_level8_20261108124602', 'session_2_level13_20261108143350', 'session_1_level6_20261108121950')
New-Item -ItemType Directory -Force "$W\ab" | Out-Null
foreach ($s in $S) {
  foreach ($b in $Builds) {
    $out = "$W\ab\${Tag}_${b}_$s"
    $exe = "$W\strip_$b\BallanceMMOSimTool.exe"
    $sw = [Diagnostics.Stopwatch]::StartNew()
    $p = Start-Process -FilePath $exe -ArgumentList "--root C:\Users\USERNAME\Desktop\Ballance-Agent --replay-session D:\repos\bmmo-pubtest1\sessions\$s\server.bmjs --write-journal $out.bmjs --report-every 50000" `
         -WorkingDirectory $W -NoNewWindow -PassThru -RedirectStandardOutput "$out.out" -RedirectStandardError "$out.err"
    try { $p.ProcessorAffinity = [IntPtr](1 -shl $Cpu); $p.PriorityClass = 'High' } catch { }
    $null = $p.Handle
    $p.WaitForExit()
    $cpu = [int]$p.TotalProcessorTime.TotalMilliseconds
    $sum = (Select-String -Path "$out.out" -Pattern '^summary' | Select-Object -First 1).Line
    "$Tag $b $s wall_ms=$($sw.ElapsedMilliseconds) cpu_ms=$cpu $sum"
  }
}
