# Clean timing of the native Gameplay_Energy prototype: native_n2 (no hash, no journal), pinned, modes interleaved,
# 3 rounds on L6 + L13 replays and on a quiet --level 1 run; then one step-timing run (native_n2g) per replay.
$W = 'D:\repos\ck-engine-perf'
$Cpu = 15
function Run-One($exe, $mode, $args2, $tag) {
  $out = "$W\native\t_$tag"
  $env:BMMO_CK_NATIVE = $mode; $env:BMMO_DIAG_TIME_ROOT = 'Gameplay_Energy'
  $p = Start-Process -FilePath $exe -ArgumentList $args2 -WorkingDirectory $W -NoNewWindow -PassThru `
       -RedirectStandardOutput "$out.out" -RedirectStandardError "$out.err"
  $null = $p.Handle
  try { $p.ProcessorAffinity = [IntPtr](1 -shl $Cpu); $p.PriorityClass = 'High' } catch { }
  $p.WaitForExit()
  $dr = (Select-String -Path "$out.err" -Pattern '^diag root' | Select-Object -First 1).Line
  "$tag | $dr"
}
$root = '--root C:\Users\USERNAME\Desktop\Ballance-Agent'
$rep = @{ L6 = 'session_1_level6_20261108121950'; L13 = 'session_2_level13_20261108143350' }
foreach ($r in 1..3) {
  foreach ($k in 'L6', 'L13') {
    foreach ($m in '0', '1', '2') {
      Run-One "$W\native_n2\BallanceMMOSimTool.exe" $m "$root --replay-session D:\repos\bmmo-pubtest1\sessions\$($rep[$k])\server.bmjs --report-every 50000" "r${r}_${k}_m$m"
    }
  }
  foreach ($m in '0', '1', '2') {
    Run-One "$W\native_n2\BallanceMMOSimTool.exe" $m "$root --level 1 --ticks 20000" "r${r}_lvl1_m$m"
  }
}
foreach ($k in 'L6', 'L13') {
  $env:BMMO_DIAG_NATIVE_STEPS = "$W\native\steps_g_$k.txt"
  Run-One "$W\native_n2g\BallanceMMOSimTool.exe" '2' "$root --replay-session D:\repos\bmmo-pubtest1\sessions\$($rep[$k])\server.bmjs --report-every 50000" "steps_$k"
}
$env:BMMO_DIAG_NATIVE_STEPS = "$W\native\steps_g_lvl1.txt"
Run-One "$W\native_n2g\BallanceMMOSimTool.exe" '2' "$root --level 1 --ticks 20000" "steps_lvl1"
Remove-Item Env:BMMO_CK_NATIVE, Env:BMMO_DIAG_TIME_ROOT, Env:BMMO_DIAG_NATIVE_STEPS -ErrorAction SilentlyContinue
