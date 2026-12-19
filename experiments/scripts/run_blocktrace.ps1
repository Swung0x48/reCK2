# Diag build (strip_plandiag): one journal replayed with BMMO_CK_PLAN 0 and 1, each writing the per-frame
# building-block call trace (tick, calls, hash of id + active inputs of every call in order); prints both hashes.
param([string]$Session, [int]$Cpu = 13)
$W = 'D:\repos\ck-engine-perf'
New-Item -ItemType Directory -Force "$W\trace" | Out-Null
foreach ($m in '0', '1') {
  $out = "$W\trace\blk_m${m}_$Session"
  $env:BMMO_CK_PLAN = $m
  $env:BMMO_DIAG_BLOCK_TRACE = "$out.trace"; $env:BMMO_DIAG_SRAND = "12345"
  $p = Start-Process -FilePath "$W\strip_plandiag\BallanceMMOSimTool.exe" `
       -ArgumentList "--root C:\Users\USERNAME\Desktop\Ballance-Agent --replay-session D:\repos\bmmo-pubtest1\sessions\$Session\server.bmjs --report-every 50000" `
       -WorkingDirectory $W -NoNewWindow -PassThru -RedirectStandardOutput "$out.out" -RedirectStandardError "$out.err"
  try { $p.ProcessorAffinity = [IntPtr](1 -shl $Cpu) } catch { }
  $p.WaitForExit()
  $lines = (Get-Content "$out.trace" | Measure-Object -Line).Lines
  "m$m $Session frames=$lines sha=$((Get-FileHash "$out.trace").Hash.Substring(0,16))"
}
Remove-Item Env:BMMO_CK_PLAN, Env:BMMO_DIAG_BLOCK_TRACE, Env:BMMO_DIAG_SRAND
