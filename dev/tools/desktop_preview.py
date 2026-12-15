"""Windows-only, non-activating, read-only view of an owned Linux desktop."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
from contextlib import contextmanager

@contextmanager
def preview_session(command):
    from build_environment import background_process_options
    root=Path(__file__).resolve().parents[2]/'build/verification/previews';root.mkdir(parents=True,exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='owned-',dir=root) as directory:
        path=Path(directory).resolve()
        if not path.is_relative_to(root.resolve()):raise RuntimeError('Preview escaped its artifact root')
        linux='/mnt/'+path.drive[0].lower()+path.as_posix()[2:]
        invocation=list(command);boundary=invocation.index('--')+1
        invocation[boundary:boundary]=['env','FRAME_DESKTOP_PREVIEW_DIRECTORY='+linux]
        with (path/'viewer.log').open('wb') as output:
            child=subprocess.Popen([sys.executable,str(Path(__file__)),str(path)],stdout=output,stderr=subprocess.STDOUT,**background_process_options())
            try:yield invocation
            finally:
                (path/'stop').touch()
                try:child.wait(timeout=3)
                except subprocess.TimeoutExpired:child.terminate();child.wait(timeout=5)
                if child.returncode not in (0,None):raise RuntimeError('Read-only desktop preview failed: '+(path/'viewer.log').read_text(encoding='utf-8',errors='replace')[-2000:])

def view(directory):
    import ctypes as C
    from ctypes import wintypes as W
    user=C.WinDLL('user32',use_last_error=True);kernel=C.WinDLL('kernel32');gdi=C.WinDLL('gdi32');plus=C.WinDLL('gdiplus');shell=C.WinDLL('shlwapi')
    proc_type=C.WINFUNCTYPE(C.c_ssize_t,W.HWND,W.UINT,W.WPARAM,W.LPARAM)
    class Class(C.Structure):
        _fields_=[('style',W.UINT),('proc',proc_type),('class_extra',C.c_int),('window_extra',C.c_int),('instance',W.HINSTANCE),('icon',W.HICON),('cursor',W.HANDLE),('brush',W.HBRUSH),('menu',W.LPCWSTR),('name',W.LPCWSTR)]
    class Paint(C.Structure):
        _fields_=[('dc',W.HDC),('erase',W.BOOL),('rect',W.RECT),('restore',W.BOOL),('update',W.BOOL),('reserved',C.c_byte*32)]
    class Startup(C.Structure):
        _fields_=[('version',W.UINT),('callback',C.c_void_p),('suppress_thread',W.BOOL),('suppress_codecs',W.BOOL)]
    signatures={
        'DefWindowProcW':([W.HWND,W.UINT,W.WPARAM,W.LPARAM],C.c_ssize_t),
        'RegisterClassW':([C.POINTER(Class)],W.ATOM),
        'CreateWindowExW':([W.DWORD,W.LPCWSTR,W.LPCWSTR,W.DWORD,C.c_int,C.c_int,C.c_int,C.c_int,W.HWND,W.HMENU,W.HINSTANCE,C.c_void_p],W.HWND),
        'BeginPaint':([W.HWND,C.POINTER(Paint)],W.HDC),'EndPaint':([W.HWND,C.POINTER(Paint)],W.BOOL),
        'GetClientRect':([W.HWND,C.POINTER(W.RECT)],W.BOOL),'DestroyWindow':([W.HWND],W.BOOL),
        'SetWindowPos':([W.HWND,W.HWND,C.c_int,C.c_int,C.c_int,C.c_int,W.UINT],W.BOOL),
        'SetTimer':([W.HWND,C.c_size_t,W.UINT,C.c_void_p],C.c_size_t),'KillTimer':([W.HWND,C.c_size_t],W.BOOL),
        'InvalidateRect':([W.HWND,C.POINTER(W.RECT),W.BOOL],W.BOOL),'GetMessageW':([C.POINTER(W.MSG),W.HWND,W.UINT,W.UINT],W.BOOL),
        'TranslateMessage':([C.POINTER(W.MSG)],W.BOOL),'DispatchMessageW':([C.POINTER(W.MSG)],C.c_ssize_t)}
    for name,(arguments,result) in signatures.items():getattr(user,name).argtypes=arguments;getattr(user,name).restype=result
    kernel.GetModuleHandleW.argtypes=[W.LPCWSTR];kernel.GetModuleHandleW.restype=W.HINSTANCE
    gdi.GetStockObject.argtypes=[C.c_int];gdi.GetStockObject.restype=W.HGDIOBJ
    plus.GdiplusStartup.argtypes=[C.POINTER(C.c_size_t),C.POINTER(Startup),C.c_void_p]
    plus.GdiplusShutdown.argtypes=[C.c_size_t]
    plus.GdipCreateBitmapFromStream.argtypes=[C.c_void_p,C.POINTER(C.c_void_p)]
    plus.GdipDisposeImage.argtypes=[C.c_void_p]
    plus.GdipCreateFromHDC.argtypes=[W.HDC,C.POINTER(C.c_void_p)]
    plus.GdipDrawImageRectI.argtypes=[C.c_void_p,C.c_void_p,C.c_int,C.c_int,C.c_int,C.c_int]
    plus.GdipDeleteGraphics.argtypes=[C.c_void_p]
    shell.SHCreateMemStream.argtypes=[C.c_void_p,W.UINT];shell.SHCreateMemStream.restype=C.c_void_p
    token=C.c_size_t();startup=Startup();startup.version=1
    if plus.GdiplusStartup(C.byref(token),C.byref(startup),None):raise RuntimeError('PNG decoder startup failed')
    state={'image':None,'stream':None,'stamp':None,'shown':False}
    def release():
        if state['image']:plus.GdipDisposeImage(state['image']);state['image']=None
        if state['stream']:
            table=C.cast(state['stream'],C.POINTER(C.POINTER(C.c_void_p))).contents
            C.WINFUNCTYPE(W.ULONG,C.c_void_p)(table[2])(state['stream']);state['stream']=None
    def draw(window,dc):
        if not state['image']:return
        rect=W.RECT();user.GetClientRect(window,C.byref(rect));graphics=C.c_void_p()
        if not plus.GdipCreateFromHDC(dc,C.byref(graphics)):
            plus.GdipDrawImageRectI(graphics,state['image'],0,0,rect.right,rect.bottom);plus.GdipDeleteGraphics(graphics)
    @proc_type
    def procedure(window,message,wparam,lparam):
        if message==0x21:return 4  # MA_NOACTIVATEANDEAT, including title-bar mouse delivery.
        if message==0x113:
            if (directory/'stop').exists():user.DestroyWindow(window);return 0
            try:
                file=directory/'frame.png';stamp=file.stat().st_mtime_ns
                if stamp!=state['stamp']:
                    data=file.read_bytes()
                    if len(data)>32*1024*1024:raise RuntimeError('Unbounded preview image')
                    stream=shell.SHCreateMemStream(data,len(data));image=C.c_void_p()
                    if not stream or plus.GdipCreateBitmapFromStream(stream,C.byref(image)):raise RuntimeError('Invalid desktop PNG')
                    release();state.update(image=image,stream=stream,stamp=stamp)
                    if not state['shown']:
                        user.SetWindowPos(window,W.HWND(1),0,0,0,0,0x10|0x01|0x02|0x40);state['shown']=True
                    user.InvalidateRect(window,None,False)
            except (FileNotFoundError,PermissionError):pass
            except BaseException as error:state['error']=str(error);user.DestroyWindow(window)
            return 0
        if message==0xf:
            paint=Paint();dc=user.BeginPaint(window,C.byref(paint))
            draw(window,dc)
            user.EndPaint(window,C.byref(paint));return 0
        if message==0x318:draw(window,wparam);return 0
        if message==2:user.PostQuitMessage(0);return 0
        return user.DefWindowProcW(window,message,wparam,lparam)
    instance=kernel.GetModuleHandleW(None);name='CRoundedFrameReadonlyPreview'+str(os.getpid())
    definition=Class();definition.proc=procedure;definition.instance=instance;definition.brush=gdi.GetStockObject(4);definition.name=name
    if not user.RegisterClassW(C.byref(definition)):raise C.WinError(C.get_last_error())
    # NOACTIVATE and WS_DISABLED are creation-time guarantees, not a post-show repair.
    window=user.CreateWindowExW(0x08000080,name,'CRoundedFrame Linux Preview - read only',0x08cf0000,24,24,656,438,None,None,instance,None)
    if not window:raise C.WinError(C.get_last_error())
    user.SetTimer(window,1,250,None)  # Bounded preview cadence, independent of runtime UI restoration.
    try:
        message=W.MSG()
        while user.GetMessageW(C.byref(message),None,0,0)>0:user.TranslateMessage(C.byref(message));user.DispatchMessageW(C.byref(message))
        if state.get('error'):raise RuntimeError(state['error'])
    finally:release();plus.GdiplusShutdown(token)

if __name__=='__main__':view(Path(sys.argv[1]))
