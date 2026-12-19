# Ballanced x64 diag engine (the build tree's exe, beside its pdb) pinned to the P-core; the sampler attaches by PID from an E-core.
param([string]$Raw, [int]$Level, [string]$Out, [int]$Cpu = 4, [int]$SamplerCpu = 24, [double]$PeriodMs = 2)
$W = 'D:\repos\ck-engine-perf'
$EXE = "$W\bal_x64soft\build\BallanceMMOServer\BallanceMMOSimTool.exe"
$g = Start-Process -FilePath $EXE -ArgumentList "--root D:\repos\BallanceTASStudio\runtime\game --tas $Raw --level $Level" -WorkingDirectory $W `
     -NoNewWindow -PassThru -RedirectStandardError "$Out.err" -RedirectStandardOutput "$Out.out"
try { $g.ProcessorAffinity = [IntPtr](1 -shl $Cpu); $g.PriorityClass = 'High' } catch { }
$s = Start-Process -FilePath python -ArgumentList "-u", "$W\sampler64.py", "pid:$($g.Id)", "$Out.json", "$PeriodMs" -WorkingDirectory $W -NoNewWindow -PassThru `
     -RedirectStandardOutput "$Out.sampler.out" -RedirectStandardError "$Out.sampler.err"
# sampler left at its own priority and affinity (pinning it to an E-core at High stalled it)
$g.WaitForExit()
$s.WaitForExit(900000) | Out-Null
Get-Content "$Out.sampler.out", "$Out.sampler.err" -ErrorAction SilentlyContinue | Select-Object -Last 3
