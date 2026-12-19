# collision-overhaul SimTool (co_agent copy of build-agent, HEAD 8e0bb572) replaying a public-test server journal,
# pinned to a P-core; optional sampler attached by PID.
param([string]$Session, [string]$Out, [int]$Cpu = 4, [double]$PeriodMs = 2, [switch]$NoSample, [string]$Exe = 'D:\repos\ck-engine-perf\co_agent\BallanceMMOSimTool.exe')
$W = 'D:\repos\ck-engine-perf'
$J = "D:\repos\bmmo-pubtest1\sessions\$Session\server.bmjs"
$sw = [Diagnostics.Stopwatch]::StartNew()
$g = Start-Process -FilePath $Exe -ArgumentList "--root C:\Users\USERNAME\Desktop\Ballance-Agent --replay-session $J --report-every 5000" -WorkingDirectory $W `
     -NoNewWindow -PassThru -RedirectStandardError "$Out.err" -RedirectStandardOutput "$Out.out"
try { $g.ProcessorAffinity = [IntPtr](1 -shl $Cpu); $g.PriorityClass = 'High' } catch { }
if (-not $NoSample) {
  $s = Start-Process -FilePath python -ArgumentList "-u", "$W\sampler64.py", "pid:$($g.Id)", "$Out.json", "$PeriodMs" -WorkingDirectory $W -NoNewWindow -PassThru `
       -RedirectStandardOutput "$Out.sampler.out" -RedirectStandardError "$Out.sampler.err"
}
$g.WaitForExit()
"wall_ms $($sw.ElapsedMilliseconds)"
if (-not $NoSample) { $s.WaitForExit(900000) | Out-Null; Get-Content "$Out.sampler.out", "$Out.sampler.err" -ErrorAction SilentlyContinue | Select-Object -Last 3 }
Select-String -Path "$Out.out" -Pattern '^summary' | Select-Object -First 1 | ForEach-Object { $_.Line.Substring(0, [Math]::Min(400, $_.Line.Length)) }
