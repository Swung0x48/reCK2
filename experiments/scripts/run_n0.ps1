# N0 census runs: one SimTool per scene, each pinned to its own P-core, all at once.
# Scenes: session names (public-test server journal replays) or "lvl1" (quiet single level).
param([string]$Exe = 'D:\repos\ck-engine-perf\n0_census\BallanceMMOSimTool.exe',
      [string]$OutDir = 'D:\repos\ck-engine-perf\n0\runs',
      [string[]]$Scenes = @('lvl1', 'session_1_level6_20261108121950', 'session_2_level7_20261108123101',
                            'session_1_level8_20261108124602', 'session_2_level13_20261108143350'),
      [int[]]$Cpus = @(6, 8, 10, 12, 14))
$W = 'D:\repos\ck-engine-perf'
New-Item -ItemType Directory -Force $OutDir | Out-Null
$root = '--root C:\Users\USERNAME\Desktop\Ballance-Agent'
$env:BMMO_CK_NATIVE = '0'; $env:BMMO_DIAG_SRAND = '12345'
$procs = @()
for ($i = 0; $i -lt $Scenes.Count; $i++) {
  $s = $Scenes[$i]; $out = "$OutDir\$s"
  $env:BMMO_DIAG_FRAMEDIFF = "$out.census.txt"
  if ($s -eq 'lvl1') { $a = "$root --level 1 --ticks 20000" }
  else { $a = "$root --replay-session D:\repos\bmmo-pubtest1\sessions\$s\server.bmjs --report-every 50000" }
  $p = Start-Process -FilePath $Exe -ArgumentList $a -WorkingDirectory $W -NoNewWindow -PassThru -RedirectStandardOutput "$out.out" -RedirectStandardError "$out.err"
  $null = $p.Handle
  try { $p.ProcessorAffinity = [IntPtr](1 -shl $Cpus[$i % $Cpus.Count]) } catch { }
  $procs += [pscustomobject]@{ Scene = $s; Proc = $p }
}
Remove-Item Env:BMMO_DIAG_FRAMEDIFF, Env:BMMO_CK_NATIVE, Env:BMMO_DIAG_SRAND -ErrorAction SilentlyContinue
foreach ($x in $procs) {
  $x.Proc.WaitForExit()
  $f = "$OutDir\$($x.Scene).census.txt"
  $lines = if (Test-Path $f) { (Get-Content $f | Measure-Object -Line).Lines } else { 0 }
  "$($x.Scene) exit=$($x.Proc.ExitCode) census_lines=$lines"
}
