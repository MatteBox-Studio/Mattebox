import ctypes as C
from ctypes import wintypes as W
import json
from pathlib import Path
import subprocess
import sys
import time
import threading
import os

ROOT=Path(__file__).resolve().parents[2]
OUTPUT=ROOT/'dev/artifacts/acceptance';OUTPUT.mkdir(parents=True,exist_ok=True)
sys.path.insert(0,str(ROOT/'dev/tools'))
from build_environment import wsl_command,run_background
if os.name!='nt':raise SystemExit('Native Windows preview acceptance requires Windows')
user=C.WinDLL('user32',use_last_error=True)
user.GetForegroundWindow.restype=W.HWND
user.GetWindowTextW.argtypes=[W.HWND,W.LPWSTR,C.c_int]
user.IsWindowVisible.argtypes=[W.HWND]
user.GetClassNameW.argtypes=[W.HWND,W.LPWSTR,C.c_int]
def window_class(window):
    value=C.create_unicode_buffer(256);user.GetClassNameW(window,value,len(value));return value.value
callback=C.WINFUNCTYPE(W.BOOL,W.HWND,W.LPARAM)
user.EnumWindows.argtypes=[callback,W.LPARAM]
seen=foreground=above=0
violations=[]
captured=False
def capture(window):
    from desktop_capture import png
    class Header(C.Structure):
        _fields_=[('size',W.DWORD),('width',W.LONG),('height',W.LONG),('planes',W.WORD),('bits',W.WORD),('compression',W.DWORD),('bytes',W.DWORD),('xppm',W.LONG),('yppm',W.LONG),('used',W.DWORD),('important',W.DWORD)]
    gdi=C.WinDLL('gdi32');rect=W.RECT();user.GetWindowRect.argtypes=[W.HWND,C.POINTER(W.RECT)];user.GetWindowRect(window,C.byref(rect));width=rect.right-rect.left;height=rect.bottom-rect.top
    gdi.CreateCompatibleDC.argtypes=[W.HDC];gdi.CreateCompatibleDC.restype=W.HDC;dc=gdi.CreateCompatibleDC(None)
    gdi.CreateDIBSection.argtypes=[W.HDC,C.POINTER(Header),W.UINT,C.POINTER(C.c_void_p),W.HANDLE,W.DWORD];gdi.CreateDIBSection.restype=W.HBITMAP
    header=Header();header.size=C.sizeof(Header);header.width=width;header.height=-height;header.planes=1;header.bits=32
    bits=C.c_void_p();bitmap=gdi.CreateDIBSection(dc,C.byref(header),0,C.byref(bits),None,0)
    gdi.SelectObject.argtypes=[W.HDC,W.HGDIOBJ];gdi.SelectObject.restype=W.HGDIOBJ;old=gdi.SelectObject(dc,bitmap)
    user.PrintWindow.argtypes=[W.HWND,W.HDC,W.UINT];user.PrintWindow(window,dc,2)
    raw=C.string_at(bits,width*height*4)
    assert all(value>200 for value in raw[(100*width+100)*4:(100*width+100)*4+3]),'Preview client did not render the Linux fixture'
    (OUTPUT/'background-preview.png').write_bytes(png(width,height,raw,width*4))
    gdi.SelectObject(dc,old);gdi.DeleteObject.argtypes=[W.HGDIOBJ];gdi.DeleteObject(bitmap);gdi.DeleteDC.argtypes=[W.HDC];gdi.DeleteDC(dc)
log=OUTPUT/'background-preview.log'
source='/mnt/'+ROOT.drive[0].lower()+ROOT.as_posix()[2:]
command=wsl_command(source,['python3','dev/tools/isolated_linux_desktop.py','--','xmessage','-timeout','6','-geometry','500x200+64+64','Linux desktop preview'])
with log.open('wb') as output:
    results=[]
    def execute():
        try:results.append(run_background(command,stdout=output,stderr=subprocess.STDOUT).returncode)
        except BaseException as error:results.append(str(error))
    worker=threading.Thread(target=execute);worker.start()
    deadline=time.monotonic()+90
    while worker.is_alive() and time.monotonic()<deadline:
        active=user.GetForegroundWindow();windows=[]
        @callback
        def collect(window,_):
            if user.IsWindowVisible(window):windows.append(window)
            return True
        user.EnumWindows(collect,0)
        for index,window in enumerate(windows):
            if not window_class(window).startswith('CRoundedFrameReadonlyPreview'):continue
            seen+=1
            if seen>30 and not captured:
                capture(window);captured=True
                for frame in (ROOT/'build/verification/previews').glob('owned-*/frame.png'):
                    (OUTPUT/'background-source.png').write_bytes(frame.read_bytes())
            if window==active:foreground+=1
            active_class=window_class(active)
            if active in windows and active_class not in {'Progman','WorkerW','Shell_TrayWnd','Shell_SecondaryTrayWnd'} and index<windows.index(active):
                above+=1;violations.append({'active_class':active_class,'preview_rank':index,'foreground_rank':windows.index(active)})
        time.sleep(.05)
    worker.join(timeout=10);code=results[0] if results else -1
result=dict(exit_code=code,visible_samples=seen,foreground_samples=foreground,above_foreground_samples=above,violations=violations)
(OUTPUT/'background-preview.json').write_text(json.dumps(result,indent=2),encoding='utf-8')
print(json.dumps(result))
assert code==0 and seen>0 and foreground==0 and above==0
