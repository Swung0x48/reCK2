# Second matrix: Ballanced x64 + x86/2002 with the CK per-manager diag, and the retail original (timed + sampled).
param([int]$Cpu = 4)
$W = 'D:\repos\ck-engine-perf'
$GAME = 'D:\repos\BallanceTASStudio\runtime\game'
$REF = 'D:\repos\BallanceTASStudio\runtime\reference'
$recs = @(
  @{ name='SR01'; raw='SR01_1_14_457_264'; lvl=1 },
  @{ name='HS01'; raw='HS01_4740_1_30_344'; lvl=1 },
  @{ name='HS12'; raw='HS12_9670_4_24_849'; lvl=12 }
)
$out = "$W\matrix2"; New-Item -ItemType Directory -Force $out | Out-Null
foreach ($c in $recs) {
  $raw = "$W\rec\$($c.raw).raw"
  for ($r = 1; $r -le 3; $r++) {
    & "$W\run_pinned.ps1" -Cpu $Cpu -Exe "$W\bal_diag.exe" -ArgList "--root $GAME --tas $raw --level $($c.lvl)" -Out "$out\x64_$($c.name)_$r" | Add-Content "$out\log.txt"
    $d = "$out\x86_$($c.name)_$r"; New-Item -ItemType Directory -Force $d | Out-Null
    & "$W\run_pinned.ps1" -Cpu $Cpu -Exe "$W\bal86_diag.exe" -ArgList "--studio-host --batch --physics 2002 --tas $raw --level $($c.lvl) --root $GAME --out $d" -Out "$out\x86_$($c.name)_$r" | Add-Content "$out\log.txt"
    & "$W\run_retail.ps1" -Tas "$REF\$($c.raw)\record.tas" -Level $c.lvl -Out "$out\retail_$($c.name)_$r" -Cpu $Cpu | Add-Content "$out\log.txt"
  }
  for ($r = 1; $r -le 2; $r++) {
    & "$W\run_retail_sampled.ps1" -Tas "$REF\$($c.raw)\record.tas" -Level $c.lvl -Out "$out\retailS_$($c.name)_$r" -Cpu $Cpu | Add-Content "$out\log.txt"
  }
  "done $($c.name)" | Add-Content "$out\log.txt"
}
"MATRIX2-DONE" | Add-Content "$out\log.txt"
