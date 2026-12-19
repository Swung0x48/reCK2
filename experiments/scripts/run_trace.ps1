# Diag build (strip_diag): one journal replayed with particle light updates off (0) and on (1), each writing the
# particle trace (every particle block call's script-visible result) and its replay journal.
param([string]$Session, [int]$Cpu = 13)
$W = 'D:\repos\ck-engine-perf'
New-Item -ItemType Directory -Force "$W\trace" | Out-Null
foreach ($light in '0', '1') {
  $out = "$W\trace\${light}_$Session"
  $env:BMMO_PARTICLE_LIGHT = $light; $env:BMMO_DIAG_SRAND = "12345"
  $env:BMMO_DIAG_PARTICLE_TRACE = "$out.trace"
  $p = Start-Process -FilePath "$W\strip_diag\BallanceMMOSimTool.exe" `
       -ArgumentList "--root C:\Users\USERNAME\Desktop\Ballance-Agent --replay-session D:\repos\bmmo-pubtest1\sessions\$Session\server.bmjs --write-journal $out.bmjs --report-every 50000" `
       -WorkingDirectory $W -NoNewWindow -PassThru -RedirectStandardOutput "$out.out" -RedirectStandardError "$out.err"
  try { $p.ProcessorAffinity = [IntPtr](1 -shl $Cpu) } catch { }
  $p.WaitForExit()
  $lines = (Get-Content "$out.trace" | Measure-Object -Line).Lines
  "light=$light $Session trace_lines=$lines sha=$((Get-FileHash "$out.trace").Hash.Substring(0,16)) $((Select-String -Path "$out.out" -Pattern '^summary' | Select-Object -First 1).Line)"
}
Remove-Item Env:BMMO_PARTICLE_LIGHT, Env:BMMO_DIAG_PARTICLE_TRACE, Env:BMMO_DIAG_SRAND
