# Native Gameplay_Energy prototype: one SimTool per (journal, BMMO_CK_NATIVE mode), pinned; root timing
# (BMMO_DIAG_TIME_ROOT) always, per-call state hashes (BMMO_DIAG_STATE_HASH) with -Hash, block trace with -Blocks.
param([string]$Tag = 'n1', [int]$Cpu = 15, [string[]]$Modes = @('0', '1'), [string]$Exe = 'D:\repos\ck-engine-perf\native_n1\BallanceMMOSimTool.exe',
      [string[]]$Sessions = @('session_1_level6_20261108121950'), [switch]$Hash, [switch]$Journal)
$W = 'D:\repos\ck-engine-perf'
New-Item -ItemType Directory -Force "$W\native" | Out-Null
foreach ($s in $Sessions) {
  foreach ($m in $Modes) {
    $out = "$W\native\${Tag}_m${m}_$s"
    $env:BMMO_CK_NATIVE = $m; $env:BMMO_DIAG_TIME_ROOT = 'Gameplay_Energy'; $env:BMMO_DIAG_SRAND = '12345'
    if ($Hash) { $env:BMMO_DIAG_STATE_HASH = "$out.hash" } else { Remove-Item Env:BMMO_DIAG_STATE_HASH -ErrorAction SilentlyContinue }
    $jr = if ($Journal) { "--write-journal $out.bmjs" } else { '' }
    $p = Start-Process -FilePath $Exe -ArgumentList "--root C:\Users\USERNAME\Desktop\Ballance-Agent --replay-session D:\repos\bmmo-pubtest1\sessions\$s\server.bmjs $jr --report-every 50000" `
         -WorkingDirectory $W -NoNewWindow -PassThru -RedirectStandardOutput "$out.out" -RedirectStandardError "$out.err"
    $null = $p.Handle
    try { $p.ProcessorAffinity = [IntPtr](1 -shl $Cpu); $p.PriorityClass = 'High' } catch { }
    $p.WaitForExit()
    $nat = (Select-String -Path "$out.err" -Pattern '^ck native' | Select-Object -First 1).Line
    $dr = (Select-String -Path "$out.err" -Pattern '^diag root' | Select-Object -First 1).Line
    $sum = (Select-String -Path "$out.out" -Pattern '^summary' | Select-Object -First 1).Line
    $hs = if ($Hash) { (Get-FileHash "$out.hash").Hash.Substring(0, 16) } else { '' }
    "$Tag m$m $s cpu_ms=$([int]$p.TotalProcessorTime.TotalMilliseconds) | $dr | $nat | $sum $hs"
  }
}
Remove-Item Env:BMMO_CK_NATIVE, Env:BMMO_DIAG_TIME_ROOT, Env:BMMO_DIAG_SRAND -ErrorAction SilentlyContinue
Remove-Item Env:BMMO_DIAG_STATE_HASH -ErrorAction SilentlyContinue
