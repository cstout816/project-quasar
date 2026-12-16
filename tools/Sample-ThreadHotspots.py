"""Sample where the busiest threads of a running recomp process spend time.

Suspends each chosen thread about once a millisecond, reads its instruction
pointer, and resolves it against the build's MSVC .map file. Prints the leaf
functions by share of samples, per thread. Read-only apart from the brief
suspensions; it never writes to the process.

usage: Sample-ThreadHotspots.py <pid> <map> [--seconds 15] [--threads 3] [--top 30]
"""
import argparse
import bisect
import collections
import ctypes
import re
import time
from ctypes import wintypes as wt

k32 = ctypes.WinDLL("kernel32", use_last_error=True)
TH32CS_SNAPTHREAD = 0x4
THREAD_ACCESS = 0x0002 | 0x0008 | 0x0040  # suspend/resume, get context, query
CONTEXT_CONTROL = 0x100001
RIP_OFFSET, RSP_OFFSET, FLAGS_OFFSET, CONTEXT_SIZE = 0xF8, 0x98, 0x30, 1232


class THREADENTRY32(ctypes.Structure):
    _fields_ = [("dwSize", wt.DWORD), ("cntUsage", wt.DWORD), ("th32ThreadID", wt.DWORD),
                ("th32OwnerProcessID", wt.DWORD), ("tpBasePri", wt.LONG),
                ("tpDeltaPri", wt.LONG), ("dwFlags", wt.DWORD)]


class MODULEENTRY32W(ctypes.Structure):
    _fields_ = [("dwSize", wt.DWORD), ("th32ModuleID", wt.DWORD), ("th32ProcessID", wt.DWORD),
                ("GlblcntUsage", wt.DWORD), ("ProccntUsage", wt.DWORD),
                ("modBaseAddr", ctypes.c_void_p), ("modBaseSize", wt.DWORD),
                ("hModule", wt.HMODULE), ("szModule", ctypes.c_wchar * 256),
                ("szExePath", ctypes.c_wchar * 260)]


k32.CreateToolhelp32Snapshot.restype = wt.HANDLE
k32.OpenThread.restype = wt.HANDLE
k32.OpenProcess.restype = wt.HANDLE
k32.ReadProcessMemory.argtypes = [wt.HANDLE, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_size_t,
                                  ctypes.POINTER(ctypes.c_size_t)]
k32.CloseHandle.argtypes = [wt.HANDLE]
k32.SuspendThread.argtypes = [wt.HANDLE]
k32.ResumeThread.argtypes = [wt.HANDLE]
k32.GetThreadContext.argtypes = [wt.HANDLE, ctypes.c_void_p]
k32.GetThreadTimes.argtypes = [wt.HANDLE] + [ctypes.POINTER(ctypes.c_ulonglong)] * 4


def threads(pid):
    snap = k32.CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0)
    entry = THREADENTRY32()
    entry.dwSize = ctypes.sizeof(entry)
    out = []
    ok = k32.Thread32First(snap, ctypes.byref(entry))
    while ok:
        if entry.th32OwnerProcessID == pid:
            out.append(entry.th32ThreadID)
        ok = k32.Thread32Next(snap, ctypes.byref(entry))
    k32.CloseHandle(snap)
    return out


def modules(pid):
    """(base, size, name) of every module; the first is the EXE."""
    snap = k32.CreateToolhelp32Snapshot(0x8 | 0x10, pid)
    entry = MODULEENTRY32W()
    entry.dwSize = ctypes.sizeof(entry)
    out = []
    ok = k32.Module32FirstW(snap, ctypes.byref(entry))
    while ok:
        out.append((entry.modBaseAddr, entry.modBaseSize, entry.szModule))
        ok = k32.Module32NextW(snap, ctypes.byref(entry))
    k32.CloseHandle(snap)
    return out


def text_range(process, base):
    """RVA range of the EXE's .text section, from its PE header in memory."""
    hdr = ctypes.create_string_buffer(4096)
    got = ctypes.c_size_t()
    if not base or not k32.ReadProcessMemory(process, ctypes.c_void_p(base), hdr, 4096,
                                             ctypes.byref(got)):
        return 0, 0
    raw = hdr.raw
    pe = int.from_bytes(raw[0x3C:0x40], "little")
    nsec = int.from_bytes(raw[pe + 6:pe + 8], "little")
    opt = int.from_bytes(raw[pe + 20:pe + 22], "little")
    sec = pe + 24 + opt
    for i in range(nsec):
        entry = raw[sec + 40 * i: sec + 40 * (i + 1)]
        if entry[:5] == b".text":
            vsize = int.from_bytes(entry[8:12], "little")
            rva = int.from_bytes(entry[12:16], "little")
            return rva, rva + vsize
    return 0, 0


def cpu_time(handle):
    t = [ctypes.c_ulonglong() for _ in range(4)]
    k32.GetThreadTimes(handle, *[ctypes.byref(x) for x in t])
    return t[2].value + t[3].value


def load_map(path):
    preferred, syms = 0x140000000, []
    line_re = re.compile(r"^\s*[0-9a-fA-F]{4}:[0-9a-fA-F]{8}\s+(\S+)\s+([0-9a-fA-F]{16})\s+(f\s+)?")
    with open(path, errors="replace") as f:
        for line in f:
            if "Preferred load address is" in line:
                preferred = int(line.split()[-1], 16)
                continue
            m = line_re.match(line)
            if m and m.group(3):
                syms.append((int(m.group(2), 16) - preferred, m.group(1)))
    syms.sort()
    return [s[0] for s in syms], [s[1] for s in syms]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("pid", type=int)
    ap.add_argument("map")
    ap.add_argument("--seconds", type=float, default=15)
    ap.add_argument("--threads", type=int, default=3)
    ap.add_argument("--top", type=int, default=30)
    ap.add_argument("--tid", type=int, action="append", help="sample these thread IDs")
    ap.add_argument("--chain", type=int, default=1,
                    help="EXE return addresses to show for samples outside the EXE")
    a = ap.parse_args()

    rvas, names = load_map(a.map)
    process = k32.OpenProcess(0x0010 | 0x0400, False, a.pid)
    stack = ctypes.create_string_buffer(65536)
    got = ctypes.c_size_t()
    mods = modules(a.pid)
    base = mods[0][0] if mods else None
    exe_size = mods[0][1] if mods else 0
    text_lo, text_hi = text_range(process, base)
    handles = {}
    for tid in threads(a.pid):
        h = k32.OpenThread(THREAD_ACCESS, False, tid)
        if h:
            handles[tid] = h
    before = {tid: cpu_time(h) for tid, h in handles.items()}
    time.sleep(1.0)
    busy = sorted(handles, key=lambda t: cpu_time(handles[t]) - before[t], reverse=True)[:a.threads]
    if a.tid:
        busy = [t for t in a.tid if t in handles]
    load = {t: (cpu_time(handles[t]) - before[t]) / 1e7 for t in busy}

    buf = ctypes.create_string_buffer(CONTEXT_SIZE + 16)
    ctx = (ctypes.addressof(buf) + 15) & ~15
    counts = {t: collections.Counter() for t in busy}
    start_cpu = {t: cpu_time(handles[t]) for t in busy}
    end = time.perf_counter() + a.seconds
    samples = 0
    while time.perf_counter() < end:
        for t in busy:
            h = handles[t]
            if k32.SuspendThread(h) == 0xFFFFFFFF:
                continue
            ctypes.memset(ctx, 0, CONTEXT_SIZE)
            ctypes.c_uint32.from_address(ctx + FLAGS_OFFSET).value = CONTEXT_CONTROL
            ok = k32.GetThreadContext(h, ctx)
            rip = ctypes.c_uint64.from_address(ctx + RIP_OFFSET).value if ok else 0
            rsp = ctypes.c_uint64.from_address(ctx + RSP_OFFSET).value if ok else 0
            caller = None
            if rsp and not (base <= rip < base + exe_size):
                # Outside the EXE: name the first EXE return address on the
                # stack, so a wait or driver call is charged to its caller.
                ok = False
                for size in (65536, 16384, 4096, 1024):  # the stack may end sooner
                    ok = k32.ReadProcessMemory(process, ctypes.c_void_p(rsp), stack, size,
                                               ctypes.byref(got))
                    if ok:
                        break
                if ok:
                    chain = []
                    for off in range(0, got.value - 7, 8):
                        v = int.from_bytes(stack.raw[off:off + 8], "little")
                        if base + text_lo <= v < base + text_hi:
                            j = bisect.bisect_right(rvas, v - base) - 1
                            name = names[j] if j >= 0 else "?"
                            if not chain or chain[-1] != name:
                                chain.append(name)
                            if len(chain) >= a.chain:
                                break
                    caller = " <- ".join(chain) if chain else None
            k32.ResumeThread(h)
            rva = rip - base if base and rip >= base else -1
            if 0 <= rva < (rvas[-1] + (1 << 20) if rvas else 0):
                i = bisect.bisect_right(rvas, rva) - 1
                counts[t][names[i] if i >= 0 else "?"] += 1
            else:
                owner = next((m[2] for m in mods if m[0] <= rip < m[0] + m[1]), "?")
                counts[t]["[" + owner + "] <- " + (caller or "?")] += 1
        samples += 1
        time.sleep(0.001)
    for t in busy:
        used = (cpu_time(handles[t]) - start_cpu[t]) / 1e7
        total = sum(counts[t].values()) or 1
        print(f"== thread {t}: cpu {used:.2f}s of {a.seconds:.0f}s ({used / a.seconds:.0%}), "
              f"warm-up load {load[t]:.0%}, {total} samples")
        for name, n in counts[t].most_common(a.top):
            print(f"  {n / total:6.1%}  {name}")
    for h in handles.values():
        k32.CloseHandle(h)


if __name__ == "__main__":
    main()
