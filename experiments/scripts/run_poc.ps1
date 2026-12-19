# Compact-frame PoC runs: one SimTool per (scene, config), pinned.  A config is "mode" or "mode:opt" or "mode:opt:exitEvery"
# (BMMO_CK_NATIVE, BMMO_CK_NATIVE_OPT, BMMO_CK_NATIVE_EXIT_EVERY).  Scenes: session names (server journal replays) or
# "lvl1" (quiet single level).  -Hash writes the per-call state hash, -Journal the physics journal (both slow the run).
param([string]$Tag = 'p3', [int]$Cpu = 15, [string[]]$Configs = @('0', '3'), [string]$Exe = 'D:\repos\ck-engine-perf\native_p3\BallanceMMOSimTool.exe',
      [string[]]$Scenes = @('session_1_level6_20261108121950'), [switch]$Hash, [switch]$Journal, [int]$Rounds = 1, [string]$OutDir = 'D:\repos\ck-engine-perf\poc\runs')
$W = 'D:\repos\ck-engine-perf'
New-Item -ItemType Directory -Force $OutDir | Out-Null
$root = '--root C:\Users\USERNAME\Desktop\Ballance-Agent'
foreach ($r in 1..$Rounds) {
  foreach ($s in $Scenes) {
    foreach ($c in $Configs) {
      $parts = $c.Split(':'); $m = $parts[0]; $o = if ($parts.Length -gt 1) { $parts[1] } else { '0' }; $e = if ($parts.Length -gt 2) { $parts[2] } else { '0' }
      $name = "${Tag}_m${m}_o${o}_e${e}_$s"; if ($Rounds -gt 1) { $name = "r${r}_$name" }
      $out = "$OutDir\$name"
      $env:BMMO_CK_NATIVE = $m; $env:BMMO_CK_NATIVE_OPT = $o; $env:BMMO_CK_NATIVE_EXIT_EVERY = $e
      $env:BMMO_DIAG_TIME_ROOT = 'Gameplay_Energy'; $env:BMMO_DIAG_SRAND = '12345'
      if ($Hash) { $env:BMMO_DIAG_STATE_HASH = "$out.hash" } else { Remove-Item Env:BMMO_DIAG_STATE_HASH -ErrorAction SilentlyContinue }
      if ($s -eq 'lvl1') { $a = "$root --level 1 --ticks 20000" }
      else {
        $jr = if ($Journal) { "--write-journal $out.bmjs" } else { '' }
        $a = "$root --replay-session D:\repos\bmmo-pubtest1\sessions\$s\server.bmjs $jr --report-every 50000"
      }
      $p = Start-Process -FilePath $Exe -ArgumentList $a -WorkingDirectory $W -NoNewWindow -PassThru -RedirectStandardOutput "$out.out" -RedirectStandardError "$out.err"
      $null = $p.Handle
      try { $p.ProcessorAffinity = [IntPtr](1 -shl $Cpu); $p.PriorityClass = 'High' } catch { }
      $p.WaitForExit()
      $dr = (Select-String -Path "$out.err" -Pattern '^diag root' | Select-Object -First 1).Line
      $nat = (Select-String -Path "$out.err" -Pattern '^ck native' | Select-Object -First 1).Line
      $cp = (Select-String -Path "$out.err" -Pattern '^ck compact: opt' | Select-Object -First 1).Line
      $hs = if ($Hash -and (Test-Path "$out.hash")) { (Get-FileHash "$out.hash").Hash.Substring(0, 16) } else { '' }
      $js = if ($Journal -and (Test-Path "$out.bmjs")) { (Get-FileHash "$out.bmjs").Hash.Substring(0, 16) } else { '' }
      "$name | $dr | $nat | $cp | hash=$hs journal=$js"
    }
  }
}
Remove-Item Env:BMMO_CK_NATIVE, Env:BMMO_CK_NATIVE_OPT, Env:BMMO_CK_NATIVE_EXIT_EVERY, Env:BMMO_DIAG_TIME_ROOT, Env:BMMO_DIAG_SRAND -ErrorAction SilentlyContinue
Remove-Item Env:BMMO_DIAG_STATE_HASH -ErrorAction SilentlyContinue
