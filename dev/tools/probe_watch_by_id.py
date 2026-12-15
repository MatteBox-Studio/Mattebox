"""Owned temporary-directory probe for by-ID directory handle rename sharing."""
import ctypes as C
from ctypes import wintypes as W
import json
from pathlib import Path
import tempfile

k=C.WinDLL('kernel32',use_last_error=True)
k.CreateFileW.argtypes=[W.LPCWSTR,W.DWORD,W.DWORD,C.c_void_p,W.DWORD,W.DWORD,W.HANDLE]
k.CreateFileW.restype=W.HANDLE
k.OpenFileById.argtypes=[W.HANDLE,C.c_void_p,W.DWORD,W.DWORD,C.c_void_p,W.DWORD]
k.OpenFileById.restype=W.HANDLE
k.ReOpenFile.argtypes=[W.HANDLE,W.DWORD,W.DWORD,W.DWORD]
k.ReOpenFile.restype=W.HANDLE
k.GetFileInformationByHandle.argtypes=[W.HANDLE,C.c_void_p]
k.CloseHandle.argtypes=[W.HANDLE]
k.MoveFileExW.argtypes=[W.LPCWSTR,W.LPCWSTR,W.DWORD]
k.CreateEventW.argtypes=[C.c_void_p,W.BOOL,W.BOOL,W.LPCWSTR]
k.CreateEventW.restype=W.HANDLE
k.ReadDirectoryChangesW.argtypes=[W.HANDLE,C.c_void_p,W.DWORD,W.BOOL,W.DWORD,C.c_void_p,C.c_void_p,C.c_void_p]
k.CancelIoEx.argtypes=[W.HANDLE,C.c_void_p]
k.GetOverlappedResult.argtypes=[W.HANDLE,C.c_void_p,C.c_void_p,W.BOOL]
class Overlapped(C.Structure):
    _fields_=[('internal',C.c_size_t),('internal_high',C.c_size_t),('offset',W.DWORD),('offset_high',W.DWORD),('event',W.HANDLE)]
class Information(C.Structure):
    _fields_=[('attributes',W.DWORD),('creation',W.FILETIME),('access',W.FILETIME),('write',W.FILETIME),('volume',W.DWORD),('size_hi',W.DWORD),('size_lo',W.DWORD),('links',W.DWORD),('index_hi',W.DWORD),('index_lo',W.DWORD)]
class IdentityValue(C.Union):
    _fields_=[('file_id',C.c_longlong),('extended',C.c_ubyte*16)]
class Identifier(C.Structure):
    _fields_=[('size',W.DWORD),('type',C.c_int),('identifier',IdentityValue)]
invalid=C.c_void_p(-1).value
results=[]
with tempfile.TemporaryDirectory(prefix='crf-byid-watch-') as temporary:
    root=Path(temporary)
    for backend in ('path','by-id-from-directory','by-id-from-volume','reopened'):
        parent=root/backend;nested=parent/'nested';nested.mkdir(parents=True)
        handle=k.CreateFileW(str(nested),0x80,7,None,3,0x02000000,None)
        if handle in (None,invalid):raise C.WinError(C.get_last_error())
        native=handle;error=0;information=Information()
        if backend!='path':
            if not k.GetFileInformationByHandle(handle,C.byref(information)):raise C.WinError(C.get_last_error())
            identity=Identifier(C.sizeof(Identifier),0,IdentityValue((information.index_hi<<32)|information.index_lo))
            volume=None
            if backend=='by-id-from-volume':
                volume=k.CreateFileW(chr(92)*2+'.'+chr(92)+root.drive,0,7,None,3,0,None)
                hint=volume
            else:hint=handle
            C.set_last_error(0)
            native=k.ReOpenFile(handle,1,7,0x02000000|0x40000000) if backend=='reopened' else k.OpenFileById(hint,C.byref(identity),1,7,None,0x02000000|0x40000000)
            error=C.get_last_error();k.CloseHandle(handle)
            if volume not in (None,invalid):k.CloseHandle(volume)
        opened=native not in (None,invalid)
        event=k.CreateEventW(None,True,False,None);io=Overlapped();io.event=event;buffer=C.create_string_buffer(1024)
        armed=False;arm_error=0
        if opened:
            C.set_last_error(0);armed=bool(k.ReadDirectoryChangesW(native,buffer,1024,False,0x1f,None,C.byref(io),None));arm_error=C.get_last_error()
        C.set_last_error(0);renamed=bool(k.MoveFileExW(str(parent),str(parent)+'-renamed',0));rename_error=C.get_last_error()
        if opened:
            if armed:
                k.CancelIoEx(native,C.byref(io));done=W.DWORD();k.GetOverlappedResult(native,C.byref(io),C.byref(done),True)
            k.CloseHandle(native)
        k.CloseHandle(event)
        results.append(dict(backend=backend,opened=opened,open_error=error,read_armed=armed,read_error=arm_error,renamed=renamed,rename_error=rename_error))
print(json.dumps(results,indent=2))
