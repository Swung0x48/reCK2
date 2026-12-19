# btstudio retail play on our own game copy; the copy's Player.exe is pinned to one P-core at High priority as soon as it appears.
param([string]$Tas, [int]$Level, [string]$Out, [int]$Cpu = 4)
$B = 'D:\repos\BallanceTASStudio\runtime\release\BallanceTASStudio-1.11.1-win-x64\btstudio.exe'
$Copy = 'D:\repos\ck-engine-perf\retail-copy'
$job = Start-Job -ArgumentList $Copy, $Cpu -ScriptBlock {
  param($Copy, $Cpu)
  $deadline = (Get-Date).AddSeconds(120); $done = @{}
  while ((Get-Date) -lt $deadline) {
    foreach ($p in Get-Process Player -ErrorAction SilentlyContinue) {
      if ($done.ContainsKey($p.Id)) { continue }
      try { if ($p.Path -like "$Copy*") { $p.ProcessorAffinity = [IntPtr](1 -shl $Cpu); $p.PriorityClass = 'High'; $done[$p.Id] = 1; "pinned $($p.Id)" } } catch { }
    }
    Start-Sleep -Milliseconds 20
  }
}
& $B retail play $Tas --level $Level --copy $Copy > "$Out.txt" 2>&1
"exit=$LASTEXITCODE"
Stop-Job $job; Receive-Job $job; Remove-Job $job
