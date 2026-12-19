# Sampled profiles of the Ballanced x64 engine (sampler attaches by PID, stack copied while suspended, walked after resume).
$W = 'D:\repos\ck-engine-perf'
$runs = @(@('HS12_9670_4_24_849', 12, 'p_hs12_1'), @('HS12_9670_4_24_849', 12, 'p_hs12_2'),
          @('HS01_4740_1_30_344', 1, 'p_hs01_1'), @('HS01_4740_1_30_344', 1, 'p_hs01_2'))
foreach ($r in $runs) {
  & "$W\run_sampled64.ps1" -Raw "$W\rec\$($r[0]).raw" -Level $r[1] -Out "$W\prof\$($r[2])" -PeriodMs 2 | Add-Content "$W\prof\log2.txt"
  "end $($r[2])" | Add-Content "$W\prof\log2.txt"
}
'PROF64-DONE' | Add-Content "$W\prof\log2.txt"
