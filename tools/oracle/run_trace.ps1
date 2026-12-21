# Writes one oracle trace (docs/spec/oracle-trace.md) with the SimTool of a BallanceMMO experiment tree
# that apply_oracle_trace.py has patched and that has been built.
#
#   run_trace.ps1 -Tree <experiment tree> -GameRoot <game dir> -OutDir <folder> -Name <trace name> -Ticks <n>
#                 (-Level <n> | -Journal <server.bmjs>) [-Cpu <logical cpu>] [-Plan <debug plan>]
#   run_trace.ps1 -Tree ... -GameRoot ... -OutDir ... -Name ... -Level <n> -Tas <record.tas> [-Cpu ...] [-Plan ...]
#
# -Tas plays a TASSupport record with the SimTool's --tas (a tree that has it, BallanceMMO x87-soft): the record
# (u32 decompressed size, then zlib) is unpacked to <OutDir>\<Name>.tasraw, the raw frames --tas reads, and the
# record itself is only read. The run lasts as long as the record, so -Ticks is not used; the SimTool's own
# defaults are the 2002 recipe. Its stderr (<Name>.err) says whether the level finished ("tas: Level_Finish at
# frame N"), and its exit code is 0 when it did and 3 when it did not.
#
# The SimTool is taken from <Tree>\build-agent\BallanceMMOServer, the build directory of the tree's own build script.
# The SimTool and its DLLs are copied to <OutDir>\bin first, because other work rebuilds the tree. The trace
# is <OutDir>\<Name>.trace, the tool's output <Name>.out / .err. The plain interpreter is switched on
# (BMMO_CK_PLAN=0, BMMO_CK_NATIVE=0). BMMO_DIAG_SRAND=12345 asks for a fixed CRT rand seed; it only takes effect
# in a tree that has that diagnostic. BMMO_PARTICLE_LIGHT=0 keeps the particles' full update in both kinds of run
# (apply_oracle_trace.py), so a level and a public-test replay are exported with the same host switches.
# -Plan sets BMMO_DIAG_PLAN, the exporter's debug plan ("400:kill;900:lifeup;1200:score=3;1300:lives=0", docs/spec/oracle-trace.md);
# without it the variable is cleared.
param([Parameter(Mandatory)][string]$Tree,
      [Parameter(Mandatory)][string]$GameRoot,
      [Parameter(Mandatory)][string]$OutDir,
      [Parameter(Mandatory)][string]$Name,
      [int]$Ticks = 0,
      [int]$Level = 0,
      [string]$Journal = '',
      [string]$Tas = '',
      [int]$Cpu = -1,
      [string]$Plan = '')
$ErrorActionPreference = 'Stop'
if ($Tas) {
  if ($Level -le 0 -or $Journal) { throw '-Tas needs -Level and no -Journal' }
} else {
  if (($Level -gt 0) -eq ($Journal -ne '')) { throw 'give exactly one of -Level and -Journal' }
  if ($Ticks -le 0) { throw 'give -Ticks' }
}
$build = Join-Path $Tree 'build-agent\BallanceMMOServer'
$bin = Join-Path $OutDir 'bin'
New-Item -ItemType Directory -Force $bin | Out-Null
Copy-Item (Join-Path $build 'BallanceMMOSimTool.exe') $bin -Force
Get-ChildItem $build -Filter *.dll | Copy-Item -Destination $bin -Force
$exe = Join-Path $bin 'BallanceMMOSimTool.exe'
"simtool built $((Get-Item (Join-Path $build 'BallanceMMOSimTool.exe')).LastWriteTime.ToString('s'))"

$trace = Join-Path $OutDir "$Name.trace"
if ($Tas) {
  $bytes = [IO.File]::ReadAllBytes((Resolve-Path $Tas))
  $size = [BitConverter]::ToUInt32($bytes, 0)
  $packed = New-Object IO.MemoryStream($bytes, 6, ($bytes.Length - 6))   # skip the size and the 2-byte zlib header
  $inflate = New-Object IO.Compression.DeflateStream($packed, [IO.Compression.CompressionMode]::Decompress)
  $frames = New-Object IO.MemoryStream
  $inflate.CopyTo($frames)
  $raw = $frames.ToArray()
  if ($raw.Length -ne $size -or ($size % 8) -ne 0) { throw "bad TAS record $Tas ($($raw.Length) of $size bytes)" }
  $tasraw = Join-Path $OutDir "$Name.tasraw"
  [IO.File]::WriteAllBytes($tasraw, $raw)
  "tas $Tas : $($size / 8) frames -> $tasraw"
  $a = "--root `"$GameRoot`" --level $Level --tas `"$tasraw`""
}
elseif ($Level -gt 0) { $a = "--root `"$GameRoot`" --level $Level --ticks $Ticks" }
else { $a = "--root `"$GameRoot`" --replay-session `"$Journal`" --ticks $Ticks --report-every 50000" }
$env:BMMO_CK_PLAN = '0'; $env:BMMO_CK_NATIVE = '0'; $env:BMMO_DIAG_SRAND = '12345'; $env:BMMO_PARTICLE_LIGHT = '0'
$env:BMMO_DIAG_ORACLE = $trace
if ($Plan) { $env:BMMO_DIAG_PLAN = $Plan } else { Remove-Item Env:BMMO_DIAG_PLAN -ErrorAction SilentlyContinue }
try {
  $p = Start-Process -FilePath $exe -ArgumentList $a -WorkingDirectory $OutDir -NoNewWindow -PassThru `
         -RedirectStandardOutput (Join-Path $OutDir "$Name.out") -RedirectStandardError (Join-Path $OutDir "$Name.err")
} finally {
  Remove-Item Env:BMMO_CK_PLAN, Env:BMMO_CK_NATIVE, Env:BMMO_DIAG_SRAND, Env:BMMO_PARTICLE_LIGHT, Env:BMMO_DIAG_ORACLE, Env:BMMO_DIAG_PLAN -ErrorAction SilentlyContinue
}
$null = $p.Handle
if ($Cpu -ge 0) { $p.ProcessorAffinity = [IntPtr](1L -shl $Cpu) }
$p.WaitForExit()
$size = if (Test-Path $trace) { (Get-Item $trace).Length } else { 0 }
"exit=$($p.ExitCode) trace=$trace bytes=$size"
