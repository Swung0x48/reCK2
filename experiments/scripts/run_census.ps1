# Census diag (strip_census): per-block Execute counts + inclusive cycles of one root script over public-test journals.
param([string]$Root = 'Gameplay_Energy', [int]$Cpu = 14,
      [string[]]$Sessions = @('session_2_level13_20261108143350', 'session_1_level6_20261108121950'))
$W = 'D:\repos\ck-engine-perf'
New-Item -ItemType Directory -Force "$W\census" | Out-Null
foreach ($s in $Sessions) {
  $out = "$W\census\${Root}_$s"
  $env:BMMO_DIAG_CENSUS = $Root; $env:BMMO_DIAG_CENSUS_OUT = "$out.txt"
  $p = Start-Process -FilePath "$W\strip_census\BallanceMMOSimTool.exe" `
       -ArgumentList "--root C:\Users\USERNAME\Desktop\Ballance-Agent --replay-session D:\repos\bmmo-pubtest1\sessions\$s\server.bmjs --report-every 50000" `
       -WorkingDirectory $W -NoNewWindow -PassThru -RedirectStandardOutput "$out.out" -RedirectStandardError "$out.err"
  $null = $p.Handle
  try { $p.ProcessorAffinity = [IntPtr](1 -shl $Cpu) } catch { }
  $p.WaitForExit()
  "$s exit=$($p.ExitCode) lines=$((Get-Content "$out.txt" -ErrorAction SilentlyContinue | Measure-Object -Line).Lines)"
}
Remove-Item Env:BMMO_DIAG_CENSUS, Env:BMMO_DIAG_CENSUS_OUT
