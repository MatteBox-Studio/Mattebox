"""Plain Win32 caption control: no Qt, custom chrome or application callbacks."""
import ctypes
from ctypes import wintypes as W
import json
from pathlib import Path
import threading
import time

from capture_resize import USER, bounds, mouse
from desktop_input_policy import require_interactive_desktop_authorization


def main():
    require_interactive_desktop_authorization()
    ready=threading.Event()
    state={}
    procedure=ctypes.WINFUNCTYPE(ctypes.c_ssize_t,W.HWND,W.UINT,W.WPARAM,W.LPARAM)
    USER.DefWindowProcW.restype=ctypes.c_ssize_t
    USER.DefWindowProcW.argtypes=[W.HWND,W.UINT,W.WPARAM,W.LPARAM]

    class WindowClass(ctypes.Structure):
        _fields_=[('style',W.UINT),('procedure',procedure),('class_extra',ctypes.c_int),
                  ('window_extra',ctypes.c_int),('instance',W.HINSTANCE),('icon',W.HICON),
                  ('cursor',W.HANDLE),('background',W.HBRUSH),('menu',W.LPCWSTR),('name',W.LPCWSTR)]
    USER.CreateWindowExW.restype=W.HWND
    USER.CreateWindowExW.argtypes=[W.DWORD,W.LPCWSTR,W.LPCWSTR,W.DWORD,
                                  ctypes.c_int,ctypes.c_int,ctypes.c_int,ctypes.c_int,
                                  W.HWND,W.HMENU,W.HINSTANCE,ctypes.c_void_p]

    def window_thread():
        state['thread']=ctypes.windll.kernel32.GetCurrentThreadId()
        callback=procedure(USER.DefWindowProcW)
        window_class=WindowClass();window_class.procedure=callback
        window_class.name='CRoundedFrameNativeReference';window_class.background=6
        if not USER.RegisterClassW(ctypes.byref(window_class)):
            ready.set();return
        hwnd=USER.CreateWindowExW(8,window_class.name,'Native caption reference',0x10cf0000,
                                  100,20,900,650,None,None,None,None)
        state['hwnd']=hwnd
        ready.set()
        if not hwnd:return
        msg=W.MSG()
        while USER.GetMessageW(ctypes.byref(msg),None,0,0)>0:
            USER.TranslateMessage(ctypes.byref(msg));USER.DispatchMessageW(ctypes.byref(msg))
        USER.DestroyWindow(hwnd)
        USER.UnregisterClassW(window_class.name,None)

    thread=threading.Thread(target=window_thread)
    thread.start()
    if not ready.wait(10):raise RuntimeError('Native window did not initialize')
    hwnd=state['hwnd']
    if not hwnd:raise ctypes.WinError()
    samples=[]
    try:
        USER.SetWindowPos(hwnd,-1,0,0,0,0,0x0043)
        USER.SetForegroundWindow(hwnd);time.sleep(.3)
        for cycle in range(8):
            dx,dy=((43,27),(-43,-27),(17,-23),(-17,23))[cycle%4]
            before=bounds(hwnd);start=(before[0]+300,before[1]+20)
            mouse(0x8001,*start);time.sleep(.08)
            point=W.POINT();USER.GetCursorPos(ctypes.byref(point))
            USER.WindowFromPoint.argtypes=[W.POINT];USER.WindowFromPoint.restype=W.HWND
            under_pointer=USER.WindowFromPoint(point)
            mouse(2);time.sleep(.04)
            for step in range(1,9):
                mouse(0x8001,start[0]+round(dx*step/8),start[1]+round(dy*step/8))
                time.sleep(.025)
            time.sleep(.08);moving=bounds(hwnd);mouse(4)
            time.sleep(.3);released=bounds(hwnd)
            if moving[:2]==before[:2]:
                hit=USER.SendMessageW(hwnd,0x84,0,(start[1]<<16)|(start[0]&0xffff))
                raise RuntimeError(f'Native caption drag did not execute: hit={hit}, foreground={USER.GetForegroundWindow()}, target={hwnd}, cursor={(point.x,point.y)}, requested={start}, under_pointer={under_pointer}')
            samples.append({'cycle':cycle+1,'before':before,'moving':moving,'released':released})
        output=Path(__file__).resolve().parents[1]/'artifacts/widgets/caption-plain-win32.json'
        output.write_text(json.dumps(samples,indent=2),encoding='utf-8')
        print(json.dumps(samples))
    finally:
        mouse(4);USER.PostThreadMessageW(state['thread'],0x12,0,0)
        thread.join(5)
        if thread.is_alive():raise RuntimeError('Native reference window did not exit')


if __name__=='__main__':
    main()
