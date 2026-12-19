# Timing matrix: each run pinned to logical CPU 4 (a P-core), High priority, one process at a time.
param([int]$Runs = 3, [int]$Cpu = 4)
$W = 'D:\repos\ck-engine-perf'
$GAME = 'D:\repos\BallanceTASStudio\runtime\game'
$X86 = 'D:\repos\BallanceTASStudio\runtime\engine\store10\x86p2002\BallanceMMOSimTool.exe'
$recs = @(
  @{ name='SR01'; raw='SR01_1_14_457_264'; lvl=1;  tas='fixtures/tas/SR01_e51759cef1e6.tas'; L='Level_01' },
  @{ name='HS01'; raw='HS01_4740_1_30_344'; lvl=1; tas='fixtures/tas/HS01_fabfcbf78bb8.tas'; L='Level_01' },
  @{ name='HS12'; raw='HS12_9670_4_24_849'; lvl=12; tas='fixtures/tas/HS12_02b04d02b259.tas'; L='Level_12' }
)
$out = "$W\matrix"; New-Item -ItemType Directory -Force $out | Out-Null
function Run($tag, $exe, $argl, $wd) {
  $f = "$out\$tag"
  $p = Start-Process -FilePath $exe -ArgumentList $argl -WorkingDirectory $wd -NoNewWindow -PassThru `
       -RedirectStandardError "$f.err" -RedirectStandardOutput "$f.out"
  try { $p.ProcessorAffinity = [IntPtr](1 -shl $Cpu); $p.PriorityClass = 'High' } catch { }
  $p.WaitForExit()
  "$tag exit=$($p.ExitCode)" | Add-Content "$out\log.txt"
}
for ($r = 1; $r -le $Runs; $r++) {
  foreach ($c in $recs) {
    $raw = "$W\rec\$($c.raw).raw"
    Run "bal_plain_$($c.name)_$r" "$W\bal_plain.exe" "--root $GAME --tas $raw --level $($c.lvl)" $W
    Run "bal_diag_$($c.name)_$r"  "$W\bal_diag.exe"  "--root $GAME --tas $raw --level $($c.lvl)" $W
    $d = "$out\x86_2002_$($c.name)_$r"; New-Item -ItemType Directory -Force $d | Out-Null
    Run "x86_2002_$($c.name)_$r" $X86 "--studio-host --batch --physics 2002 --tas $raw --level $($c.lvl) --root $GAME --out $d" $W
    $bt = "$W\ballance-tas"
    Run "bt_native_$($c.name)_$r" "$W\bt_plain.exe" "replay-level assets $($c.tas) --level $($c.L) --skip-opening --until-finish --ballance-runtime" $bt
    Run "bt_virtools_$($c.name)_$r" "$W\bt_plain.exe" "replay-level assets $($c.tas) --level $($c.L) --skip-opening --until-finish" $bt
    Run "btprof_native_$($c.name)_$r" "$W\bt_prof.exe" "replay-level assets $($c.tas) --level $($c.L) --skip-opening --until-finish --ballance-runtime" $bt
    Run "btprof_virtools_$($c.name)_$r" "$W\bt_prof.exe" "replay-level assets $($c.tas) --level $($c.L) --skip-opening --until-finish" $bt
  }
}
"MATRIX-DONE" | Add-Content "$out\log.txt"
