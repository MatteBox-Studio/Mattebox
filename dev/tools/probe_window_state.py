import ctypes
from ctypes import wintypes
import json
import time
import sys
import psutil
from pathlib import Path
from generate_application_info import load_application

user = ctypes.windll.user32
gdi = ctypes.windll.gdi32
user.SetProcessDPIAware()
user.GetWindowRgn.argtypes = [wintypes.HWND, wintypes.HANDLE]
gdi.CreateRectRgn.restype = wintypes.HANDLE
gdi.GetRgnBox.argtypes = [wintypes.HANDLE, ctypes.POINTER(wintypes.RECT)]
gdi.DeleteObject.argtypes = [wintypes.HANDLE]
root=Path(__file__).resolve().parents[2]
product=load_application(root/'dev/config/application.json')['product']
owner=(root/'build'/(product+'.exe')).resolve()
callback = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
handles = []

@callback
def visit(hwnd, _):
    pid = wintypes.DWORD()
    user.GetWindowThreadProcessId(hwnd, ctypes.byref(pid))
    try:
        matches = Path(psutil.Process(pid.value).exe()).resolve() == owner
    except (psutil.Error, OSError):
        matches = False
    title = ctypes.create_unicode_buffer(256)
    user.GetWindowTextW(hwnd, title, len(title))
    if matches and user.IsWindowVisible(hwnd) and title.value == product:
        handles.append(hwnd)
    return True

user.EnumWindows(visit, 0)
for hwnd in handles:
    def sample():
        bounds, client, region = wintypes.RECT(), wintypes.RECT(), wintypes.RECT()
        user.GetWindowRect(hwnd, ctypes.byref(bounds))
        user.GetClientRect(hwnd, ctypes.byref(client))
        handle = gdi.CreateRectRgn(0, 0, 0, 0)
        kind = user.GetWindowRgn(hwnd, handle)
        gdi.GetRgnBox(handle, ctypes.byref(region))
        gdi.DeleteObject(handle)
        as_list = lambda rect: [rect.left, rect.top, rect.right, rect.bottom]
        print(json.dumps(dict(hwnd=hwnd, maximized=bool(user.IsZoomed(hwnd)),
                              window=as_list(bounds), client=as_list(client),
                              region_kind=kind, region=as_list(region))), flush=True)
    sample()
    if '--maximize' in sys.argv:
        user.PostMessageW(hwnd, 0x112, 0xF030, 0)
        time.sleep(.5)
        sample()
