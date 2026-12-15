"""Compare chrome modes using identical binary, content, DPI, and client size."""
import ctypes
from ctypes import wintypes
import json
import os
from pathlib import Path
from generate_application_info import load_application
import subprocess
import time
import psutil
try:
    from native_memory_regions import sample_regions
except ModuleNotFoundError:
    from dev.tools.native_memory_regions import sample_regions

ROOT=Path(__file__).resolve().parents[2]
PRODUCT=load_application(ROOT/'dev/config/application.json')['product']
USER=ctypes.windll.user32
USER.SetProcessDPIAware()
CALLBACK=ctypes.WINFUNCTYPE(wintypes.BOOL,wintypes.HWND,wintypes.LPARAM)

class MemoryCounters(ctypes.Structure):
    _fields_=[('cb',wintypes.DWORD),('faults',wintypes.DWORD)]+[
        (name,ctypes.c_size_t) for name in ('peak_ws','ws','peak_paged','paged',
        'peak_nonpaged','nonpaged','pagefile','peak_pagefile','private','private_ws')
    ]+[('shared_commit',ctypes.c_ulonglong)]

def private_working_set(pid):
    kernel=ctypes.windll.kernel32
    kernel.OpenProcess.restype=wintypes.HANDLE
    kernel.CloseHandle.argtypes=[wintypes.HANDLE]
    query=ctypes.windll.psapi.GetProcessMemoryInfo
    query.argtypes=[wintypes.HANDLE,ctypes.POINTER(MemoryCounters),wintypes.DWORD]
    handle=kernel.OpenProcess(0x410,False,pid)
    if not handle:return None
    try:
        counters=MemoryCounters();counters.cb=ctypes.sizeof(counters)
        if not query(handle,ctypes.byref(counters),counters.cb):return None
        return round(counters.private_ws/1048576,2) if counters.private_ws else None
    finally:
        kernel.CloseHandle(handle)

def measure(mode, settle_seconds=2, initial_client_size=(1000,650)):
    env=dict(os.environ,QT_PLUGIN_PATH=r'C:\Qt\6.11.1\msvc2022_64\plugins')
    env.update(WIDGETS_UI_SCALE='100',QT_SCALE_FACTOR='1',WIDGETS_THEME='dark')
    env['PATH']=r'C:\Qt\6.11.1\msvc2022_64\bin;'+env['PATH']
    env.pop('FRAMELESS_FORCE_CUSTOM_CHROME',None)
    env['FRAMELESS_FORCE_SYSTEM_CHROME']='1' if mode=='system' else '0'
    process=subprocess.Popen([str(ROOT/'build'/(PRODUCT+'.exe')),'--no-state'],env=env)
    handles=[]
    def find(hwnd,_):
        pid=wintypes.DWORD()
        USER.GetWindowThreadProcessId(hwnd,ctypes.byref(pid))
        title=ctypes.create_unicode_buffer(256)
        USER.GetWindowTextW(hwnd,title,len(title))
        if pid.value==process.pid and USER.IsWindowVisible(hwnd):
            handles.append(hwnd)
        return True
    try:
        def client_area(hwnd):
            rect=wintypes.RECT()
            return rect.right*rect.bottom if USER.GetClientRect(hwnd,ctypes.byref(rect)) else 0
        deadline=time.monotonic()+15
        hwnd=None
        while hwnd is None and time.monotonic()<deadline:
            handles.clear()
            USER.EnumWindows(CALLBACK(find),0)
            candidates=[]
            for candidate in handles:
                rect=wintypes.RECT()
                if USER.GetClientRect(candidate,ctypes.byref(rect)) and rect.right>=640 and rect.bottom>=278:
                    candidates.append(candidate)
            if candidates:
                hwnd=max(candidates,key=lambda candidate: client_area(candidate))
                break
            time.sleep(.1)
        assert hwnd,'No visible app window'
        # The native shadow helper is a visible top-level HWND in the same
        # process. Product/title text is configurable, so select the real
        # application surface by client area instead of a stale caption.
        outer,client=wintypes.RECT(),wintypes.RECT()
        USER.GetWindowRect(hwnd,ctypes.byref(outer));USER.GetClientRect(hwnd,ctypes.byref(client))
        extra_x=outer.right-outer.left-client.right
        extra_y=outer.bottom-outer.top-client.bottom
        if initial_client_size:
            USER.SetWindowPos(hwnd,-1,20,20,initial_client_size[0]+extra_x,
                              initial_client_size[1]+extra_y,0x0040)
        peak=0
        until=time.monotonic()+settle_seconds
        while time.monotonic()<until:
            peak=max(peak,psutil.Process(process.pid).memory_full_info().private)
            time.sleep(.05)
        info=psutil.Process(process.pid).memory_full_info()
        rect=wintypes.RECT()
        USER.GetClientRect(hwnd,ctypes.byref(rect))
        baseline_client=(rect.right,rect.bottom)
        result={'mode':mode,'private_MiB':round(info.private/1048576,2),
                'settle_seconds':settle_seconds,
                'threads':psutil.Process(process.pid).num_threads(),
                'private_working_set_MiB':private_working_set(process.pid),
                'private_working_set_method':'PROCESS_MEMORY_COUNTERS_EX2',
                'sampled_peak_private_MiB':round(peak/1048576,2),
                'working_set_MiB':round(info.rss/1048576,2),
                'client_px':[rect.right,rect.bottom],
                'private_regions_before_resize':sample_regions(process.pid)}
        USER.SendMessageW(hwnd,0x231,0,0)
        for i in range(20):
            USER.SetWindowPos(hwnd,0,20,20,1050+(i%2)*200,650+(i%2)*100,0x0014)
            time.sleep(.04)
        USER.SendMessageW(hwnd,0x232,0,0)
        USER.SetWindowPos(hwnd,0,20,20,baseline_client[0]+extra_x,baseline_client[1]+extra_y,0x0014)
        time.sleep(.5)
        result['after_resize_private_MiB']=round(psutil.Process(process.pid).memory_full_info().private/1048576,2)
        result['after_resize_private_working_set_MiB']=private_working_set(process.pid)
        USER.GetClientRect(hwnd,ctypes.byref(rect))
        result['after_resize_client_px']=[rect.right,rect.bottom]
        result['private_regions_after_resize']=sample_regions(process.pid)
        return result
    finally:
        if hwnd:USER.PostMessageW(hwnd,0x10,0,0)
        process.wait(timeout=10)

if __name__=='__main__':
    results=[measure(mode) for mode in ('system','custom')]
    target=ROOT/'dev/artifacts/widgets/chrome-memory.json'
    target.parent.mkdir(parents=True,exist_ok=True)
    target.write_text(json.dumps(results,indent=2),encoding='utf-8')
    print(json.dumps(results))
