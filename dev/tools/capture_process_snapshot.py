"""Capture a local-only dump through the existing identity-bound native helper."""
import argparse
import ctypes as C
from ctypes import wintypes as W
import json
from pathlib import Path
import subprocess
import time
import psutil


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--pid',type=int,required=True)
    parser.add_argument('--expected-exe',type=Path,required=True)
    parser.add_argument('--output',type=Path,required=True)
    args=parser.parse_args();args.output.mkdir(parents=True,exist_ok=True)
    kernel=C.WinDLL('kernel32',use_last_error=True)
    kernel.OpenProcess.argtypes=[W.DWORD,W.BOOL,W.DWORD];kernel.OpenProcess.restype=W.HANDLE
    kernel.QueryFullProcessImageNameW.argtypes=[W.HANDLE,W.DWORD,W.LPWSTR,C.POINTER(W.DWORD)]
    kernel.CloseHandle.argtypes=[W.HANDLE]
    handle=kernel.OpenProcess(0x410,True,args.pid)
    if not handle:raise C.WinError(C.get_last_error())
    try:
        path=C.create_unicode_buffer(32768);length=W.DWORD(len(path))
        if not kernel.QueryFullProcessImageNameW(handle,0,path,C.byref(length)):raise C.WinError(C.get_last_error())
        actual=Path(path.value.removeprefix('\\\\?\\')).resolve()
        if actual!=args.expected_exe.resolve():raise RuntimeError('Process executable identity mismatch')
        process=psutil.Process(args.pid)
        with process.oneshot():
            receipt=dict(pid=args.pid,executable=str(actual),birth=process.create_time(),cpu=process.cpu_times()._asdict(),io=process.io_counters()._asdict(),threads=[t._asdict() for t in process.threads()],memory=process.memory_info()._asdict(),local_only=True,application_terminated=False)
        start=time.monotonic();startup=subprocess.STARTUPINFO();startup.lpAttributeList={'handle_list':[int(handle)]}
        helper=Path(__file__).resolve().parents[2]/'build/FrameDiagnostics.exe'
        child=subprocess.Popen([str(helper),'--frame-capture-snapshot',str(int(handle)),str(args.pid),str(args.output.resolve())],startupinfo=startup,close_fds=True,creationflags=subprocess.CREATE_NO_WINDOW)
        try:receipt['helper_exit']=child.wait(timeout=15)
        except subprocess.TimeoutExpired:
            child.kill();child.wait(timeout=5);receipt['helper_timeout']=True
        receipt['capture_seconds']=time.monotonic()-start
        receipt['dumps']=[dict(name=p.name,bytes=p.stat().st_size) for p in args.output.glob('*.dmp')]
        (args.output/'capture.json').write_text(json.dumps(receipt,indent=2),encoding='utf-8')
        print(json.dumps(receipt))
    finally:kernel.CloseHandle(handle)


if __name__=='__main__':main()
