"""Sampling profiler for a 64-bit process with full call stacks (dbghelp StackWalk64 + pdb symbols). Diag only.

  python sampler64.py EXE_PATH_PREFIX OUT.json [period_ms]

Waits for a process whose image path starts with the prefix, then about every period suspends its first thread,
walks its stack with StackWalk64, resumes it, and keeps the frame addresses. At the end the unique addresses are
symbolized (SymFromAddrW) and OUT.json gets {"samples": [[t, [frame names innermost first]], ...]}.
"""
import ctypes, ctypes.wintypes as wt, json, os, sys, time, collections

PREFIX = os.path.normcase(sys.argv[1])
OUT = sys.argv[2]
PERIOD = float(sys.argv[3]) / 1000.0 if len(sys.argv) > 3 else 0.001

k32 = ctypes.WinDLL('kernel32', use_last_error=True)
dbg = ctypes.WinDLL('dbghelp', use_last_error=True)
winmm = ctypes.WinDLL('winmm'); winmm.timeBeginPeriod(1)
k32.OpenProcess.restype = wt.HANDLE
k32.OpenThread.restype = wt.HANDLE
k32.CreateToolhelp32Snapshot.restype = wt.HANDLE


class PROCESSENTRY32W(ctypes.Structure):
    _fields_ = [('dwSize', wt.DWORD), ('cntUsage', wt.DWORD), ('th32ProcessID', wt.DWORD), ('th32DefaultHeapID', ctypes.c_size_t),
                ('th32ModuleID', wt.DWORD), ('cntThreads', wt.DWORD), ('th32ParentProcessID', wt.DWORD), ('pcPriClassBase', ctypes.c_long),
                ('dwFlags', wt.DWORD), ('szExeFile', ctypes.c_wchar * 260)]


class THREADENTRY32(ctypes.Structure):
    _fields_ = [('dwSize', wt.DWORD), ('cntUsage', wt.DWORD), ('th32ThreadID', wt.DWORD), ('th32OwnerProcessID', wt.DWORD),
                ('tpBasePri', ctypes.c_long), ('tpDeltaPri', ctypes.c_long), ('dwFlags', wt.DWORD)]


class ADDRESS64(ctypes.Structure):
    _fields_ = [('Offset', ctypes.c_uint64), ('Segment', ctypes.c_uint16), ('Mode', ctypes.c_uint32)]


class STACKFRAME64(ctypes.Structure):
    _fields_ = [('AddrPC', ADDRESS64), ('AddrReturn', ADDRESS64), ('AddrFrame', ADDRESS64), ('AddrStack', ADDRESS64),
                ('FuncTableEntry', ctypes.c_void_p), ('Params', ctypes.c_uint64 * 4), ('Far', wt.BOOL), ('Virtual', wt.BOOL),
                ('Reserved', ctypes.c_uint64 * 3), ('KdHelp', ctypes.c_ubyte * 0x200)]


class SYMBOL_INFOW(ctypes.Structure):
    _fields_ = [('SizeOfStruct', wt.ULONG), ('TypeIndex', wt.ULONG), ('Reserved', ctypes.c_uint64 * 2), ('Index', wt.ULONG),
                ('Size', wt.ULONG), ('ModBase', ctypes.c_uint64), ('Flags', wt.ULONG), ('Value', ctypes.c_uint64),
                ('Address', ctypes.c_uint64), ('Register', wt.ULONG), ('Scope', wt.ULONG), ('Tag', wt.ULONG),
                ('NameLen', wt.ULONG), ('MaxNameLen', wt.ULONG), ('Name', ctypes.c_wchar * 512)]


dbg.SymFunctionTableAccess64.restype = ctypes.c_void_p
dbg.SymFunctionTableAccess64.argtypes = [wt.HANDLE, ctypes.c_uint64]
dbg.SymGetModuleBase64.restype = ctypes.c_uint64
dbg.SymGetModuleBase64.argtypes = [wt.HANDLE, ctypes.c_uint64]
FTA = ctypes.WINFUNCTYPE(ctypes.c_void_p, wt.HANDLE, ctypes.c_uint64)
GMB = ctypes.WINFUNCTYPE(ctypes.c_uint64, wt.HANDLE, ctypes.c_uint64)
dbg.StackWalk64.argtypes = [wt.DWORD, wt.HANDLE, wt.HANDLE, ctypes.POINTER(STACKFRAME64), ctypes.c_void_p,
                            ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p]


def find_process():
    if PREFIX.startswith('pid:'):
        pid = int(PREFIX[4:])
        h = k32.OpenProcess(0x1F0FFF, False, pid)
        buf = ctypes.create_unicode_buffer(1024); n = wt.DWORD(1024)
        k32.QueryFullProcessImageNameW(h, 0, buf, ctypes.byref(n))
        return pid, h, buf.value
    while True:
        snap = k32.CreateToolhelp32Snapshot(0x2, 0)
        e = PROCESSENTRY32W(); e.dwSize = ctypes.sizeof(e)
        ok = k32.Process32FirstW(snap, ctypes.byref(e))
        while ok:
            h = k32.OpenProcess(0x1F0FFF, False, e.th32ProcessID)
            if h:
                buf = ctypes.create_unicode_buffer(1024); n = wt.DWORD(1024)
                if k32.QueryFullProcessImageNameW(h, 0, buf, ctypes.byref(n)) and os.path.normcase(buf.value).startswith(PREFIX):
                    k32.CloseHandle(snap)
                    return e.th32ProcessID, h, buf.value
                k32.CloseHandle(h)
            ok = k32.Process32NextW(snap, ctypes.byref(e))
        k32.CloseHandle(snap)
        time.sleep(0.002)


def first_thread(pid):
    snap = k32.CreateToolhelp32Snapshot(0x4, 0)
    e = THREADENTRY32(); e.dwSize = ctypes.sizeof(e)
    ok = k32.Thread32First(snap, ctypes.byref(e))
    while ok:
        if e.th32OwnerProcessID == pid:
            k32.CloseHandle(snap); return e.th32ThreadID
        ok = k32.Thread32Next(snap, ctypes.byref(e))
    k32.CloseHandle(snap)


def main():
    pid, hp, image = find_process()
    t0 = time.perf_counter()
    if not PREFIX.startswith('pid:'):
        time.sleep(0.3)   # let the loader map the modules
    print('found', pid, file=sys.stderr, flush=True)
    dbg.SymSetOptions(0x00000002 | 0x00000004)  # UNDNAME | DEFERRED_LOADS
    if not dbg.SymInitializeW(hp, ctypes.c_wchar_p(os.path.dirname(image)), False):
        print('SymInitialize failed', ctypes.get_last_error()); return
    dbg.SymRefreshModuleList(hp)
    print('symbols initialized', file=sys.stderr, flush=True)
    last_refresh = time.perf_counter()
    tid = None
    for _ in range(200):
        tid = first_thread(pid)
        if tid:
            break
        time.sleep(0.005)
    ht = k32.OpenThread(0x1F03FF, False, tid)
    print('thread', tid, ht, file=sys.stderr, flush=True)

    class TBI(ctypes.Structure):
        _fields_ = [('ExitStatus', ctypes.c_long), ('TebBaseAddress', ctypes.c_void_p), ('UniqueProcess', ctypes.c_void_p),
                    ('UniqueThread', ctypes.c_void_p), ('AffinityMask', ctypes.c_size_t), ('Priority', ctypes.c_long), ('BasePriority', ctypes.c_long)]
    ntq = ctypes.WinDLL('ntdll').NtQueryInformationThread
    ntq.argtypes = [wt.HANDLE, ctypes.c_int, ctypes.c_void_p, wt.ULONG, ctypes.c_void_p]
    ntq.restype = ctypes.c_long
    tbi = TBI(); st = ntq(ht, 0, ctypes.byref(tbi), ctypes.sizeof(tbi), None)
    print('teb', hex(tbi.TebBaseAddress or 0), 'status', st, file=sys.stderr, flush=True)
    sb = ctypes.c_uint64(); got = ctypes.c_size_t()
    k32.ReadProcessMemory(hp, ctypes.c_void_p(tbi.TebBaseAddress + 8), ctypes.byref(sb), 8, ctypes.byref(got))
    stack_base = sb.value
    SNAP = 256 * 1024
    snap = (ctypes.c_ubyte * SNAP)()
    snap_lo = [0, 0]
    RPM = ctypes.WINFUNCTYPE(wt.BOOL, wt.HANDLE, ctypes.c_uint64, ctypes.c_void_p, wt.DWORD, ctypes.POINTER(wt.DWORD))

    def read_mem(h, addr, buf, size, nread):
        lo, n = snap_lo
        if lo <= addr and addr + size <= lo + n:
            ctypes.memmove(buf, ctypes.addressof(snap) + (addr - lo), size)
            if nread:
                nread[0] = size
            return True
        g = ctypes.c_size_t()
        ok = k32.ReadProcessMemory(hp, ctypes.c_void_p(addr), ctypes.c_void_p(buf), size, ctypes.byref(g))
        if nread:
            nread[0] = g.value
        return bool(ok)
    read_cb = RPM(read_mem)
    read_ptr = ctypes.cast(read_cb, ctypes.c_void_p)
    raw = (ctypes.c_ubyte * (0x4D0 + 16))()
    off = (-ctypes.addressof(raw)) % 16
    ctx_addr = ctypes.addressof(raw) + off
    fta = ctypes.cast(dbg.SymFunctionTableAccess64, ctypes.c_void_p)
    gmb = ctypes.cast(dbg.SymGetModuleBase64, ctypes.c_void_p)
    samples = []
    while True:
        code = wt.DWORD(); k32.GetExitCodeProcess(hp, ctypes.byref(code))
        if code.value != 259:
            break
        t = time.perf_counter()
        if t - last_refresh > 1.0:
            dbg.SymRefreshModuleList(hp); last_refresh = t
        if k32.SuspendThread(ht) == 0xFFFFFFFF:
            break
        ctypes.memset(ctx_addr, 0, 0x4D0)
        ctypes.c_uint32.from_address(ctx_addr + 0x30).value = 0x100003  # CONTEXT_CONTROL | INTEGER (AMD64)
        frames = []
        okc = k32.GetThreadContext(ht, ctypes.c_void_p(ctx_addr))
        rsp = ctypes.c_uint64.from_address(ctx_addr + 0x98).value
        if okc and stack_base > rsp:
            n = min(stack_base - rsp, SNAP)
            k32.ReadProcessMemory(hp, ctypes.c_void_p(rsp), snap, n, ctypes.byref(got))
            snap_lo[0], snap_lo[1] = rsp, got.value
        k32.ResumeThread(ht)
        if okc:
            sf = STACKFRAME64()
            sf.AddrPC.Offset = ctypes.c_uint64.from_address(ctx_addr + 0xF8).value; sf.AddrPC.Mode = 3
            sf.AddrFrame.Offset = ctypes.c_uint64.from_address(ctx_addr + 0xA0).value; sf.AddrFrame.Mode = 3
            sf.AddrStack.Offset = rsp; sf.AddrStack.Mode = 3
            for _ in range(128):
                if not dbg.StackWalk64(0x8664, hp, ht, ctypes.byref(sf), ctypes.c_void_p(ctx_addr), read_ptr,
                                       fta, gmb, None):
                    break
                if sf.AddrPC.Offset == 0:
                    break
                frames.append(sf.AddrPC.Offset)
        if frames:
            samples.append((round(t - t0, 5), frames))
            if len(samples) % 2000 == 0:
                print('samples', len(samples), file=sys.stderr, flush=True)
        dt = PERIOD - (time.perf_counter() - t)
        if dt > 0:
            time.sleep(dt)
    print('sampling done', len(samples), file=sys.stderr, flush=True)
    # symbolize (the process is gone: reload the module from the image for symbols)
    names = {}
    uniq = {a for _, fr in samples for a in fr}
    si = SYMBOL_INFOW(); si.SizeOfStruct = 88; si.MaxNameLen = 511
    disp = ctypes.c_uint64()
    for a in uniq:
        if dbg.SymFromAddrW(hp, ctypes.c_uint64(a), ctypes.byref(disp), ctypes.byref(si)):
            names[a] = si.Name
        else:
            mb = dbg.SymGetModuleBase64(hp, a)
            names[a] = f'?{mb:x}'
    json.dump({'image': image, 'samples': [[t, [names[a] for a in fr]] for t, fr in samples]}, open(OUT, 'w'))
    print('samples', len(samples), 'unique frames', len(uniq), OUT)


main()
