# Runs one command pinned to one logical CPU at High priority, waits, prints its wall time.
#   run_pinned.ps1 -Cpu 4 -Exe PATH -ArgList "a b c" -Out FILE
param([int]$Cpu = 4, [string]$Exe, [string]$ArgList, [string]$Out, [string]$WorkDir = "D:\repos\ck-engine-perf")
$sw = [System.Diagnostics.Stopwatch]::StartNew()
$p = Start-Process -FilePath $Exe -ArgumentList $ArgList -WorkingDirectory $WorkDir -NoNewWindow -PassThru `
     -RedirectStandardError "$Out.err" -RedirectStandardOutput "$Out.out"
try { $p.ProcessorAffinity = [IntPtr](1 -shl $Cpu); $p.PriorityClass = 'High' } catch { }
$p.WaitForExit()
$sw.Stop()
"exit=$($p.ExitCode) wall_s=$([math]::Round($sw.Elapsed.TotalSeconds,3))"
