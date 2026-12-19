"""DIAG ONLY: BMMO_DIAG_SRAND=N seeds the CRT generator right after the server world's engine is created."""
import pathlib, sys
p = pathlib.Path(sys.argv[1]) / 'BallanceMMOServer/sim/physics_world.cpp'
raw = p.read_bytes().decode('utf-8')
old = "        else warn(\"world: no particle manager - particles update in full\");\r\n"
assert raw.count(old) == 1
raw = raw.replace(old, old + "        if (const char* seed = std::getenv(\"BMMO_DIAG_SRAND\")) std::srand(static_cast<unsigned>(std::atoi(seed)));\r\n")
p.write_bytes(raw.encode('utf-8'))
print('patched', p)
