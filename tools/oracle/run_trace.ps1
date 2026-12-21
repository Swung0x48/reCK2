# Writes one oracle trace (docs/spec/oracle-trace.md) with the SimTool of a BallanceMMO experiment tree
# that apply_oracle_trace.py has patched and that has been built.
#
#   run_trace.ps1 -Tree <experiment tree> -GameRoot <game dir> -OutDir <folder> -Name <trace name> -Ticks <n>
#                 (-Level <n> | -Journal <server.bmjs>) [-Cpu <logical cpu>] [-Plan <debug plan>]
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
      [Parameter(Mandatory)][int]$Ticks,
      [int]$Level = 0,
      [string]$Journal = '',
      [int]$Cpu = -1,
      [string]$Plan = '')
$ErrorActionPreference = 'Stop'
if (($Level -gt 0) -eq ($Journal -ne '')) { throw 'give exactly one of -Level and -Journal' }
$build = Join-Path $Tree 'build-agent\BallanceMMOServer'
$bin = Join-Path $OutDir 'bin'
New-Item -ItemType Directory -Force $bin | Out-Null
Copy-Item (Join-Path $build 'BallanceMMOSimTool.exe') $bin -Force
Get-ChildItem $build -Filter *.dll | Copy-Item -Destination $bin -Force
$exe = Join-Path $bin 'BallanceMMOSimTool.exe'
"simtool built $((Get-Item (Join-Path $build 'BallanceMMOSimTool.exe')).LastWriteTime.ToString('s'))"

$trace = Join-Path $OutDir "$Name.trace"
if ($Level -gt 0) { $a = "--root `"$GameRoot`" --level $Level --ticks $Ticks" }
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
