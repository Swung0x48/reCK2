"""Debug the stack walk: attach to the running engine, time 20 walks, print the first stacks symbolized."""
import sys, time, ctypes
sys.argv = [sys.argv[0], sys.argv[1], 'unused.json']
import importlib.util
spec = importlib.util.spec_from_file_location('s64', r'D:\repos\ck-engine-perf\sampler64.py')
src = open(r'D:\repos\ck-engine-perf\sampler64.py', encoding='utf-8').read().replace('\nmain()\n', '\n')
ns = {'__name__': 's64'}
exec(compile(src, 'sampler64.py', 'exec'), ns)
k32, dbg = ns['k32'], ns['dbg']
pid, hp, image = ns['find_process']()
print('found', pid, image, flush=True)
time.sleep(1.0)
dbg.SymSetOptions(0x2 | 0x4)
t = time.perf_counter()
print('SymInitialize', dbg.SymInitializeW(hp, ctypes.c_wchar_p(r'D:\repos\ck-engine-perf\bal_x64soft\build\BallanceMMOServer'), True),
      round(time.perf_counter() - t, 3), flush=True)
tid = ns['first_thread'](pid)
ht = k32.OpenThread(0x1F03FF, False, tid)
raw = (ctypes.c_ubyte * (0x4D0 + 16))(); off = (-ctypes.addressof(raw)) % 16; ctx = ctypes.addressof(raw) + off
fta = ctypes.cast(dbg.SymFunctionTableAccess64, ctypes.c_void_p); gmb = ctypes.cast(dbg.SymGetModuleBase64, ctypes.c_void_p)
si = ns['SYMBOL_INFOW'](); si.SizeOfStruct = 88; si.MaxNameLen = 511; disp = ctypes.c_uint64()
for i in range(8):
    t = time.perf_counter()
    k32.SuspendThread(ht)
    ctypes.memset(ctx, 0, 0x4D0); ctypes.c_uint32.from_address(ctx + 0x30).value = 0x10000B
    ok = k32.GetThreadContext(ht, ctypes.c_void_p(ctx))
    sf = ns['STACKFRAME64']()
    sf.AddrPC.Offset = ctypes.c_uint64.from_address(ctx + 0xF8).value; sf.AddrPC.Mode = 3
    sf.AddrFrame.Offset = ctypes.c_uint64.from_address(ctx + 0xA0).value; sf.AddrFrame.Mode = 3
    sf.AddrStack.Offset = ctypes.c_uint64.from_address(ctx + 0x98).value; sf.AddrStack.Mode = 3
    fr = []
    for _ in range(64):
        if not dbg.StackWalk64(0x8664, hp, ht, ctypes.byref(sf), ctypes.c_void_p(ctx), None, fta, gmb, None) or sf.AddrPC.Offset == 0:
            break
        fr.append(sf.AddrPC.Offset)
    k32.ResumeThread(ht)
    dt = time.perf_counter() - t
    names = []
    t2 = time.perf_counter()
    for a in fr[:12]:
        names.append(si.Name if dbg.SymFromAddrW(hp, ctypes.c_uint64(a), ctypes.byref(disp), ctypes.byref(si)) else hex(a))
    print(f'walk {i}: ok={ok} frames={len(fr)} walk_ms={dt*1000:.2f} sym_ms={(time.perf_counter()-t2)*1000:.1f}', names, flush=True)
    time.sleep(0.05)
