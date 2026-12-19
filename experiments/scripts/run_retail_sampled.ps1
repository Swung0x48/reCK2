# run_retail.ps1 with the sampler attached (sampler on an E-core, High priority; the game pinned to the P-core).
param([string]$Tas, [int]$Level, [string]$Out, [int]$Cpu = 4, [int]$SamplerCpu = 24, [double]$PeriodMs = 1.0)
$W = 'D:\repos\ck-engine-perf'
$s = Start-Process -FilePath python -ArgumentList "$W\sampler.py", "$W\retail-copy", "$Out.samples.jsonl", "$PeriodMs" `
     -WorkingDirectory $W -NoNewWindow -PassThru -RedirectStandardOutput "$Out.sampler.out" -RedirectStandardError "$Out.sampler.err"
Start-Sleep -Milliseconds 300
try { $s.ProcessorAffinity = [IntPtr](1 -shl $SamplerCpu); $s.PriorityClass = 'High' } catch { }
& "$W\run_retail.ps1" -Tas $Tas -Level $Level -Out $Out -Cpu $Cpu
$s.WaitForExit(30000) | Out-Null
Get-Content "$Out.sampler.out", "$Out.sampler.err" -ErrorAction SilentlyContinue
