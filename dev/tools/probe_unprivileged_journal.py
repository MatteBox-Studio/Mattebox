"""Read native journal capability and only count records for an owned temp folder.
No journal is created, enabled or modified; unrelated names are never printed.
"""
import ctypes as C
from ctypes import wintypes as W
import json
from pathlib import Path
import struct
import tempfile
k=C.WinDLL('kernel32',use_last_error=True)
k.CreateFileW.argtypes=[W.LPCWSTR,W.DWORD,W.DWORD,C.c_void_p,W.DWORD,W.DWORD,W.HANDLE];k.CreateFileW.restype=W.HANDLE
k.DeviceIoControl.argtypes=[W.HANDLE,W.DWORD,C.c_void_p,W.DWORD,C.c_void_p,W.DWORD,C.POINTER(W.DWORD),C.c_void_p]
k.CloseHandle.argtypes=[W.HANDLE]
k.GetFileInformationByHandle.argtypes=[W.HANDLE,C.c_void_p]
class Information(C.Structure):
    _fields_=[('attributes',W.DWORD),('creation',W.FILETIME),('access',W.FILETIME),('write',W.FILETIME),('volume',W.DWORD),('size_hi',W.DWORD),('size_lo',W.DWORD),('links',W.DWORD),('index_hi',W.DWORD),('index_lo',W.DWORD)]
class Journal(C.Structure):
    _fields_=[('identity',C.c_ulonglong),('first',C.c_longlong),('next',C.c_longlong),('lowest',C.c_longlong),('maximum',C.c_longlong),('size',C.c_ulonglong),('delta',C.c_ulonglong)]
class Request(C.Structure):
    _fields_=[('start',C.c_longlong),('reason',W.DWORD),('closed',W.DWORD),('timeout',C.c_ulonglong),('wait',C.c_ulonglong),('identity',C.c_ulonglong)]
invalid=C.c_void_p(-1).value
with tempfile.TemporaryDirectory(prefix='crf-journal-') as temporary:
    folder=Path(temporary);directory=k.CreateFileW(str(folder),0x80,7,None,3,0x02000000,None);info=Information()
    if directory in (None,invalid) or not k.GetFileInformationByHandle(directory,C.byref(info)):raise C.WinError(C.get_last_error())
    parent_id=(info.index_hi<<32)|info.index_lo;k.CloseHandle(directory)
    handle=k.CreateFileW(chr(92)*2+'.'+chr(92)+folder.drive,0,7,None,3,0,None)
    result=dict(volume_open=handle not in (None,invalid),volume_error=C.get_last_error())
    if result['volume_open']:
        journal=Journal();returned=W.DWORD();C.set_last_error(0)
        queried=bool(k.DeviceIoControl(handle,0x900f4,None,0,C.byref(journal),C.sizeof(journal),C.byref(returned),None))
        result.update(query=queried,query_error=C.get_last_error())
        if queried:
            start=journal.next;(folder/'owned-marker.txt').write_bytes(b'owned marker')
            request=Request(start,0xffffffff,0,0,0,journal.identity);output=C.create_string_buffer(65536);C.set_last_error(0)
            read=bool(k.DeviceIoControl(handle,0x903ab,C.byref(request),C.sizeof(request),output,len(output),C.byref(returned),None))
            result.update(unprivileged_read=read,read_error=C.get_last_error(),returned_bytes=returned.value,owned_records=0)
            if read:
                at=8
                while at+24<=returned.value:
                    length,version=struct.unpack_from('<IH',output,at)
                    if length<24 or at+length>returned.value:break
                    if version==2 and struct.unpack_from('<Q',output,at+16)[0]==parent_id:result['owned_records']+=1
                    at+=length
        k.CloseHandle(handle)
print(json.dumps(result,indent=2))
