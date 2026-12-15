# Adapted read-only from SP-main/dev/tools/native_memory_regions.py.
# Source SHA256: 9567c6c1adfef41a9cf31289f79442dbaad368d37035cf95cbec2ce2a9969756
"""Read-only allocation-size attribution, never reads target memory contents."""
from __future__ import annotations

import ctypes
import sys
import argparse
import json
from pathlib import Path
from collections import Counter
from bisect import bisect_right


def private_resident_bytes(pid: int):
    """Read the kernel private working set; unavailable is never a fake zero.

    No target heap walk, memory read, working-set trimming or retained scratch.
    The caller owns PID/birth verification around its complete process sample.
    """
    if sys.platform != "win32":
        return None
    from ctypes import wintypes as W

    class Counters(ctypes.Structure):
        _fields_ = [("cb", W.DWORD), ("faults", W.DWORD)] + [
            (name, ctypes.c_size_t) for name in
            ("peak_ws", "ws", "peak_paged", "paged", "peak_nonpaged",
             "nonpaged", "pagefile", "peak_pagefile", "private", "private_ws")
        ] + [("shared_commit", ctypes.c_ulonglong)]

    kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel.OpenProcess.argtypes = [W.DWORD, W.BOOL, W.DWORD]
    kernel.OpenProcess.restype = W.HANDLE
    kernel.CloseHandle.argtypes = [W.HANDLE]
    query = ctypes.WinDLL("psapi", use_last_error=True).GetProcessMemoryInfo
    query.argtypes = [W.HANDLE, ctypes.POINTER(Counters), W.DWORD]
    query.restype = W.BOOL
    handle = kernel.OpenProcess(0x1000, False, pid)
    if not handle:
        return None
    try:
        counters = Counters()
        counters.cb = ctypes.sizeof(counters)
        if not query(handle, ctypes.byref(counters), counters.cb):
            return None
        # Older systems can accept the larger structure without supplying EX2.
        return counters.private_ws if counters.private_ws > 0 else None
    finally:
        kernel.CloseHandle(handle)


def summarize_regions(regions):
    totals = Counter()
    allocations = Counter()
    for base, size, state, kind, allocation in regions:
        if state != 0x1000:  # MEM_COMMIT; reservation is not private commit.
            continue
        label = {0x20000: "private", 0x40000: "mapped", 0x1000000: "image"}.get(kind, "other")
        totals[label] += size
        if label == "private":
            allocations[allocation] += size
    buckets = Counter()
    counts = Counter()
    for size in allocations.values():
        label = "under_64k" if size < 65536 else "64k_to_1m" if size < 1048576 else "1m_to_8m" if size < 8388608 else "8m_plus"
        buckets[label] += size
        counts[label] += 1
    largest = sorted(allocations.values(), reverse=True)[:12]
    return {"committed_bytes": dict(totals), "private_allocation_bytes": dict(buckets),
            "private_allocation_counts": dict(counts), "private_allocation_count": len(allocations),
            "largest_private_allocations": largest}


def summarize_private_resident(regions, pages):
    """Group non-shared resident pages by their VirtualQuery allocation base."""
    ordered = sorted(regions)
    starts = [region[0] for region in ordered]
    allocations = Counter()
    kinds = {}
    for address, shared in pages:
        if shared:
            continue
        index = bisect_right(starts, address) - 1
        if index < 0:
            continue
        base, size, state, kind, allocation = ordered[index]
        if state != 0x1000 or address >= base + size:
            continue
        allocations[allocation] += 4096
        kinds[allocation] = {0x20000: "private", 0x40000: "mapped", 0x1000000: "image"}.get(kind, "other")
    largest = sorted(({"allocation_base": base, "bytes": size, "kind": kinds[base]}
                      for base, size in allocations.items()), key=lambda item: item["bytes"], reverse=True)
    by_kind = Counter()
    for base, size in allocations.items():
        by_kind[kinds[base]] += size
    return {"bytes": sum(allocations.values()), "by_kind": dict(by_kind),
            "allocation_count": len(allocations), "largest_allocations": largest[:16]}


def sample_regions(pid: int) -> dict:
    # VirtualQueryEx does not inspect heap objects or GPU allocations. These
    # counters distinguish committed region sizes, not live allocation owners.
    if sys.platform != "win32" or ctypes.sizeof(ctypes.c_void_p) != 8:
        return {"supported": False, "reason": "Windows x64 region attribution only"}
    from ctypes import wintypes

    class Information(ctypes.Structure):
        _fields_ = [("BaseAddress", ctypes.c_void_p), ("AllocationBase", ctypes.c_void_p),
                    ("AllocationProtect", wintypes.DWORD), ("PartitionId", wintypes.WORD),
                    ("RegionSize", ctypes.c_size_t), ("State", wintypes.DWORD),
                    ("Protect", wintypes.DWORD), ("Type", wintypes.DWORD)]

    kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel.OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
    kernel.OpenProcess.restype = wintypes.HANDLE
    kernel.VirtualQueryEx.argtypes = [wintypes.HANDLE, ctypes.c_void_p,
                                     ctypes.POINTER(Information), ctypes.c_size_t]
    kernel.VirtualQueryEx.restype = ctypes.c_size_t
    kernel.CloseHandle.argtypes = [wintypes.HANDLE]
    kernel.CloseHandle.restype = wintypes.BOOL
    query_working_set = ctypes.WinDLL("psapi", use_last_error=True).QueryWorkingSet
    query_working_set.argtypes = [wintypes.HANDLE, ctypes.c_void_p, wintypes.DWORD]
    query_working_set.restype = wintypes.BOOL
    handle = kernel.OpenProcess(0x0400, False, pid)  # QUERY_INFORMATION only, no VM_READ/WRITE.
    if not handle:
        raise ctypes.WinError(ctypes.get_last_error())
    regions = []
    try:
        address = 0
        while address < 0x7FFFFFFF0000:
            item = Information()
            if not kernel.VirtualQueryEx(handle, address, ctypes.byref(item), ctypes.sizeof(item)):
                error = ctypes.get_last_error()
                if error == 87:  # End of target address space.
                    break
                raise ctypes.WinError(error)
            next_address = (item.BaseAddress or 0) + item.RegionSize
            if next_address <= address:
                raise RuntimeError("Non-progressing virtual memory region")
            regions.append((item.BaseAddress or 0, item.RegionSize, item.State, item.Type, item.AllocationBase or 0))
            address = next_address
        pages = None
        capacity = 65536
        while capacity <= 1048576:
            buffer = (ctypes.c_size_t * (capacity + 1))()
            if query_working_set(handle, buffer, ctypes.sizeof(buffer)):
                count = min(int(buffer[0]), capacity)
                pages = [((int(buffer[index]) >> 12) << 12, bool(int(buffer[index]) & (1 << 8)))
                         for index in range(1, count + 1)]
                break
            capacity *= 2
    finally:
        kernel.CloseHandle(handle)
    result = {"supported": True, **summarize_regions(regions)}
    if pages is not None:
        result["private_resident"] = summarize_private_resident(regions, pages)
    else:
        result["private_resident"] = {"available": False, "reason": "QueryWorkingSet failed or exceeded 1M pages"}
    return result


def checked_identity(pid, expected_exe, created_after):
    from ctypes import wintypes as W
    kernel=ctypes.WinDLL('kernel32',use_last_error=True)
    kernel.OpenProcess.argtypes=[W.DWORD,W.BOOL,W.DWORD]
    kernel.OpenProcess.restype=W.HANDLE
    kernel.CloseHandle.argtypes=[W.HANDLE]
    kernel.QueryFullProcessImageNameW.argtypes=[W.HANDLE,W.DWORD,W.LPWSTR,ctypes.POINTER(W.DWORD)]
    kernel.GetProcessTimes.argtypes=[W.HANDLE,*([ctypes.POINTER(W.FILETIME)]*4)]
    handle=kernel.OpenProcess(0x1000,False,pid)
    if not handle:raise ctypes.WinError(ctypes.get_last_error())
    try:
        path=ctypes.create_unicode_buffer(32768);length=W.DWORD(len(path))
        if not kernel.QueryFullProcessImageNameW(handle,0,path,ctypes.byref(length)):
            raise ctypes.WinError(ctypes.get_last_error())
        actual=Path(path.value).resolve()
        if actual!=Path(expected_exe).resolve():raise RuntimeError('Target executable identity mismatch')
        times=[W.FILETIME() for _ in range(4)]
        if not kernel.GetProcessTimes(handle,*(ctypes.byref(t) for t in times)):
            raise ctypes.WinError(ctypes.get_last_error())
        ticks=(times[0].dwHighDateTime<<32)|times[0].dwLowDateTime
        birth=ticks/10000000-11644473600
        if birth<created_after:raise RuntimeError('Target predates the explicitly owned diagnostic session')
        return {'pid':pid,'executable':str(actual),'creation_ticks':ticks,'created_at':birth}
    finally:kernel.CloseHandle(handle)


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--pid',type=int,required=True)
    parser.add_argument('--expected-exe',type=Path,required=True)
    parser.add_argument('--created-after',type=float,required=True)
    parser.add_argument('--output',type=Path,required=True)
    args=parser.parse_args()
    if sys.platform!='win32' or ctypes.sizeof(ctypes.c_void_p)!=8:
        parser.error('Use a Windows x64 Python runtime; no fallback or elevation is attempted')
    before=checked_identity(args.pid,args.expected_exe,args.created_after)
    report=sample_regions(args.pid)
    if checked_identity(args.pid,args.expected_exe,args.created_after)!=before:
        raise RuntimeError('Target identity changed while querying metadata')
    report.update(identity=before,reads_target_contents=False,changes_target=False,
        limits=['Committed regions are not live heap ownership or private residency',
                'Allocation stacks and GPU resources are not captured'])
    args.output.parent.mkdir(parents=True,exist_ok=True)
    args.output.write_text(json.dumps(report,indent=2),encoding='utf-8')
    print(json.dumps(report))


if __name__=='__main__':main()
