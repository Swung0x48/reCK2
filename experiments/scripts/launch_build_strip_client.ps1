param([string]$Log = 'D:\repos\ck-engine-perf\build_strip.log')
$p = Start-Process -FilePath cmd.exe -ArgumentList '/c', 'D:\repos\ck-engine-perf\build_strip_client.bat > D:\repos\ck-engine-perf\build_strip.log 2>&1' -PassThru -WindowStyle Hidden
$p.PriorityClass = 'BelowNormal'; $p.ProcessorAffinity = [IntPtr]0xFFF0000   # E-cores 16-27
$p.WaitForExit()
"exit $($p.ExitCode)"; Get-Content $Log -Tail 5
