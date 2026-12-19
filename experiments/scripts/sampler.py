"""Sampling profiler for a 32-bit process (WOW64), diag only.

Waits for a process whose image path starts with PREFIX, then about every millisecond suspends its main thread,
reads EIP/ESP and the active stack (ESP .. StackBase), resumes it, and records which of these the stack holds:
  B  a return address inside CK2.dll CKBehaviorManager::Execute / CKBeObject::ExecuteBehaviors / CKBehavior::Execute
  P  an address inside physics_RT.dll (the 2002 DLL)
  C  an address inside CK2.dll CKContext::Process
and the module of EIP. Writes one JSON line per sample to OUT.

  python sampler.py PREFIX OUT [period_ms]
"""
import bisect, numpy as np, ctypes, ctypes.wintypes as wt, json, os, sys, time

PREFIX = os.path.normcase(sys.argv[1])
OUT = sys.argv[2]
PERIOD = float(sys.argv[3]) / 1000.0 if len(sys.argv) > 3 else 0.001

k32 = ctypes.WinDLL('kernel32', use_last_error=True)
psapi = ctypes.WinDLL('psapi', use_last_error=True)
ntdll = ctypes.WinDLL('ntdll')
winmm = ctypes.WinDLL('winmm')
winmm.timeBeginPeriod(1)

PROCESS_ALL = 0x1F0FFF
THREAD_ALL = 0x1F03FF
TH32CS_SNAPPROCESS, TH32CS_SNAPTHREAD = 0x2, 0x4


class PROCESSENTRY32W(ctypes.Structure):
    _fields_ = [('dwSize', wt.DWORD), ('cntUsage', wt.DWORD), ('th32ProcessID', wt.DWORD), ('th32DefaultHeapID', ctypes.c_size_t),
                ('th32ModuleID', wt.DWORD), ('cntThreads', wt.DWORD), ('th32ParentProcessID', wt.DWORD), ('pcPriClassBase', ctypes.c_long),
                ('dwFlags', wt.DWORD), ('szExeFile', ctypes.c_wchar * 260)]


class THREADENTRY32(ctypes.Structure):
    _fields_ = [('dwSize', wt.DWORD), ('cntUsage', wt.DWORD), ('th32ThreadID', wt.DWORD), ('th32OwnerProcessID', wt.DWORD),
                ('tpBasePri', ctypes.c_long), ('tpDeltaPri', ctypes.c_long), ('dwFlags', wt.DWORD)]


class WOW64_CONTEXT(ctypes.Structure):
    _fields_ = [('raw', ctypes.c_ubyte * 0x2CC)]


class TBI(ctypes.Structure):
    _fields_ = [('ExitStatus', ctypes.c_long), ('TebBaseAddress', ctypes.c_void_p), ('UniqueProcess', ctypes.c_void_p),
                ('UniqueThread', ctypes.c_void_p), ('AffinityMask', ctypes.c_size_t), ('Priority', ctypes.c_long), ('BasePriority', ctypes.c_long)]


class MODULEINFO(ctypes.Structure):
    _fields_ = [('lpBaseOfDll', ctypes.c_void_p), ('SizeOfImage', wt.DWORD), ('EntryPoint', ctypes.c_void_p)]


k32.CreateToolhelp32Snapshot.restype = wt.HANDLE
k32.OpenProcess.restype = wt.HANDLE
k32.OpenThread.restype = wt.HANDLE


def find_process():
    while True:
        snap = k32.CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0)
        e = PROCESSENTRY32W(); e.dwSize = ctypes.sizeof(e)
        ok = k32.Process32FirstW(snap, ctypes.byref(e))
        while ok:
            if e.szExeFile.lower() == 'player.exe':
                h = k32.OpenProcess(PROCESS_ALL, False, e.th32ProcessID)
                if h:
                    buf = ctypes.create_unicode_buffer(1024); n = wt.DWORD(1024)
                    if k32.QueryFullProcessImageNameW(h, 0, buf, ctypes.byref(n)) and os.path.normcase(buf.value).startswith(PREFIX):
                        k32.CloseHandle(snap)
                        return e.th32ProcessID, h
                    k32.CloseHandle(h)
            ok = k32.Process32NextW(snap, ctypes.byref(e))
        k32.CloseHandle(snap)
        time.sleep(0.005)


def main_thread(pid):
    snap = k32.CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0)
    e = THREADENTRY32(); e.dwSize = ctypes.sizeof(e)
    ok = k32.Thread32First(snap, ctypes.byref(e)); first = None
    while ok:
        if e.th32OwnerProcessID == pid:
            first = e.th32ThreadID; break
        ok = k32.Thread32Next(snap, ctypes.byref(e))
    k32.CloseHandle(snap)
    return first


def modules(hp):
    arr = (ctypes.c_void_p * 1024)(); need = wt.DWORD()
    psapi.EnumProcessModulesEx(hp, arr, ctypes.sizeof(arr), ctypes.byref(need), 0x01)  # LIST_MODULES_32BIT
    out = []
    for i in range(need.value // ctypes.sizeof(ctypes.c_void_p)):
        if not arr[i]:
            continue
        name = ctypes.create_unicode_buffer(1024)
        psapi.GetModuleFileNameExW(hp, ctypes.c_void_p(arr[i]), name, 1024)
        mi = MODULEINFO()
        psapi.GetModuleInformation(hp, ctypes.c_void_p(arr[i]), ctypes.byref(mi), ctypes.sizeof(mi))
        out.append((mi.lpBaseOfDll, mi.lpBaseOfDll + mi.SizeOfImage, name.value))
    return out


def export_ranges(path, base, names):
    import pefile
    pe = pefile.PE(path, fast_load=True)
    pe.parse_data_directories(directories=[pefile.DIRECTORY_ENTRY['IMAGE_DIRECTORY_ENTRY_EXPORT']])
    ex = sorted((e.address, e.name.decode() if e.name else '') for e in pe.DIRECTORY_ENTRY_EXPORT.symbols)
    addrs = sorted(set(a for a, _ in ex))
    out = []
    for a, n in ex:
        if n in names:
            nxt = next((b for b in addrs if b > a), a + 0x1000)
            out.append((base + a, base + nxt, n))
    return out


def main():
    pid, hp = find_process()
    t0 = time.perf_counter()
    # wait until CK2.dll and physics_RT.dll are loaded
    mods = []
    while True:
        mods = modules(hp)
        names = [os.path.basename(m[2]).lower() for m in mods]
        if 'ck2.dll' in names and 'physics_rt.dll' in names:
            break
        code = wt.DWORD(); k32.GetExitCodeProcess(hp, ctypes.byref(code))
        if code.value != 259:
            print('process ended before the modules loaded'); return
        time.sleep(0.01)
    ck2 = next(m for m in mods if os.path.basename(m[2]).lower() == 'ck2.dll')
    phys = next(m for m in mods if os.path.basename(m[2]).lower() == 'physics_rt.dll')
    beh = export_ranges(ck2[2], ck2[0], {'?Execute@CKBehaviorManager@@QAEJM@Z', '?ExecuteBehaviors@CKBeObject@@QAEXM@Z',
                                         '?Execute@CKBehavior@@QAEHM@Z'})
    proc = export_ranges(ck2[2], ck2[0], {'?Process@CKContext@@QAEJXZ'})
    tid = main_thread(pid)
    ht = k32.OpenThread(THREAD_ALL, False, tid)
    tbi = TBI(); ntdll.NtQueryInformationThread(ht, 0, ctypes.byref(tbi), ctypes.sizeof(tbi), None)
    teb32 = tbi.TebBaseAddress + 0x2000
    sb = ctypes.c_uint32(); nread = ctypes.c_size_t()
    k32.ReadProcessMemory(hp, ctypes.c_void_p(teb32 + 4), ctypes.byref(sb), 4, ctypes.byref(nread))
    stack_base = sb.value
    ctx = WOW64_CONTEXT()
    stackbuf = (ctypes.c_uint32 * 16384)()
    f = open(OUT, 'w')
    f.write(json.dumps({'pid': pid, 'tid': tid, 'stack_base': stack_base, 'modules': [(a, b, os.path.basename(n)) for a, b, n in mods],
                        'beh': beh, 'proc': proc, 'phys': (phys[0], phys[1]), 'attach_s': time.perf_counter() - t0}) + '\n')
    mod_by_base = sorted((a, b, os.path.basename(n)) for a, b, n in mods)
    last_mod_refresh = time.perf_counter()
    images = {}

    def image(a, b):
        if a not in images:
            buf = (ctypes.c_ubyte * (b - a))()
            got = ctypes.c_size_t()
            k32.ReadProcessMemory(hp, ctypes.c_void_p(a), buf, b - a, ctypes.byref(got))
            images[a] = bytes(buf)
        return images[a]

    def is_return(w, a, b):
        img = image(a, b); o = w - a
        if o < 7 or o > len(img):
            return False
        if img[o - 5] == 0xE8:
            return True
        if img[o - 6] == 0xFF and ((img[o - 5] >> 3) & 7) == 2:
            return True
        if img[o - 2] == 0xFF and ((img[o - 1] >> 3) & 7) == 2:
            return True
        if img[o - 3] == 0xFF and ((img[o - 2] >> 3) & 7) == 2:
            return True
        if img[o - 7] == 0xFF and ((img[o - 6] >> 3) & 7) == 2:
            return True
        return False
    while True:
        code = wt.DWORD(); k32.GetExitCodeProcess(hp, ctypes.byref(code))
        if code.value != 259:
            break
        t = time.perf_counter()
        if t - last_mod_refresh > 1.0:
            mod_by_base = sorted((a, b, os.path.basename(n)) for a, b, n in modules(hp)); last_mod_refresh = t
        if k32.Wow64SuspendThread(ht) == 0xFFFFFFFF:
            break
        ctypes.memset(ctypes.byref(ctx), 0, ctypes.sizeof(ctx))
        ctypes.c_uint32.from_buffer(ctx.raw, 0).value = 0x10003  # CONTROL | INTEGER
        ok = k32.Wow64GetThreadContext(ht, ctypes.byref(ctx))
        eip = ctypes.c_uint32.from_buffer(ctx.raw, 0xB8).value
        esp = ctypes.c_uint32.from_buffer(ctx.raw, 0xC4).value
        n = 0
        if ok and stack_base > esp:
            size = min(stack_base - esp, ctypes.sizeof(stackbuf))
            k32.ReadProcessMemory(hp, ctypes.c_void_p(esp), stackbuf, size, ctypes.byref(nread))
            n = nread.value // 4
        k32.ResumeThread(ht)
        if not ok:
            continue
        arr = np.frombuffer(stackbuf, dtype=np.uint32, count=n).copy()
        arr = np.append(arr, np.uint32(eip))
        words = arr[:-1].tolist()
        flags = ''
        if any(((arr >= lo) & (arr < hi)).any() for lo, hi, _ in beh):
            flags += 'B'
        if ((arr >= phys[0]) & (arr < phys[1])).any():
            flags += 'P'
        if any(((arr >= lo) & (arr < hi)).any() for lo, hi, _ in proc):
            flags += 'C'
        bases = [a for a, _, _ in mod_by_base]

        def mod_of(w):
            i = bisect.bisect_right(bases, w) - 1
            return mod_by_base[i][2] if i >= 0 and w < mod_by_base[i][1] else None

        mod = mod_of(eip) or '?'
        chain = []
        for w in words[:8192]:
            i = bisect.bisect_right(bases, w) - 1
            if i < 0 or w >= mod_by_base[i][1]:
                continue
            a, b, nm = mod_by_base[i]
            if not is_return(w, a, b):
                continue
            tag = nm
            if any(lo <= w < hi for lo, hi, _ in beh):
                tag = 'BEH'
            elif any(lo <= w < hi for lo, hi, _ in proc):
                tag = 'PROC'
            if not chain or chain[-1] != tag:
                chain.append(tag)
            if len(chain) >= 40:
                break
        f.write(json.dumps({'t': round(t - t0, 5), 'f': flags, 'm': mod, 'c': chain}) + '\n')
        dt = PERIOD - (time.perf_counter() - t)
        if dt > 0:
            time.sleep(dt)
    f.close()
    print('sampler done', OUT)


main()
