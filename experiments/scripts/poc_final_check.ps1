# Final correctness matrix of the compact-frame PoC: per journal, interpreter vs modes 3..6, the self-check
# (opt 32) and forced exits (every 7 frames); per-call state hash + physics journal.  Jobs run in parallel,
# one P-core each; compare afterwards with poc_final_compare.sh.
$W = 'D:\repos\ck-engine-perf'
$E = "$W\native_p6\BallanceMMOSimTool.exe"
$O = "$W\poc\final"
New-Item -ItemType Directory -Force $O | Out-Null
$jobs = @(
  @{ Cpu = 15; Scene = 'session_1_level6_20261108121950';  Configs = '0', '3', '4', '5', '6', '6:32', '6:0:7' },
  @{ Cpu = 13; Scene = 'session_2_level7_20261108123101';  Configs = '0', '3', '4', '5', '6', '6:32', '6:0:7' },
  @{ Cpu = 11; Scene = 'session_1_level8_20261108124602';  Configs = '0', '3', '4', '5' },
  @{ Cpu = 9;  Scene = 'session_1_level8_20261108124602';  Configs = '6', '6:32', '6:0:7' },
  @{ Cpu = 7;  Scene = 'session_2_level13_20261108143350'; Configs = '0', '3', '4' },
  @{ Cpu = 5;  Scene = 'session_2_level13_20261108143350'; Configs = '5', '6' },
  @{ Cpu = 3;  Scene = 'session_2_level13_20261108143350'; Configs = '6:32', '6:0:7' }
)
$procs = foreach ($j in $jobs) {
  $cfg = ($j.Configs | ForEach-Object { "'$_'" }) -join ','
  $cmd = "& '$W\run_poc.ps1' -Tag f -Cpu $($j.Cpu) -Exe '$E' -Configs $cfg -Scenes '$($j.Scene)' -Hash -Journal -OutDir '$O' *> '$O\job_cpu$($j.Cpu).log'"
  Start-Process -FilePath pwsh -ArgumentList '-NoProfile', '-Command', $cmd -PassThru -WindowStyle Hidden
}
$procs | ForEach-Object { $_.WaitForExit() }
'final check done'
