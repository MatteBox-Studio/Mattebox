"""Authorized real-desktop transition recording; never changes application data."""
import argparse
import ctypes
from ctypes import wintypes as W
import json
from pathlib import Path
from generate_application_info import load_application
import time
import psutil
from PIL import ImageGrab
from capture_resize import USER, mouse, bounds
from desktop_input_policy import require_interactive_desktop_authorization


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--pid',type=int,required=True)
    parser.add_argument('--point',type=int,nargs=2,required=True)
    parser.add_argument('--button',choices=('left','right'),default='left')
    parser.add_argument('--shell-point',action='store_true',help='The observed point is an Explorer taskbar/tray icon')
    parser.add_argument('--out',type=Path,required=True)
    parser.add_argument('--frames',type=int,default=35)
    args=parser.parse_args()
    require_interactive_desktop_authorization()
    root=Path(__file__).resolve().parents[2]
    if Path(psutil.Process(args.pid).exe()).resolve()!= (root/'build'/(load_application(root/'dev/config/application.json')['product']+'.exe')).resolve():
        raise RuntimeError('Target is not this checkout executable')
    args.out.mkdir(parents=True,exist_ok=True)
    callback=ctypes.WINFUNCTYPE(W.BOOL,W.HWND,W.LPARAM)
    def windows():
        result=[]
        @callback
        def visit(hwnd,_):
            pid=W.DWORD();USER.GetWindowThreadProcessId(hwnd,ctypes.byref(pid))
            if pid.value==args.pid and USER.IsWindowVisible(hwnd):
                result.append({'hwnd':int(hwnd),'rect':bounds(hwnd)})
            return True
        USER.EnumWindows(visit,0)
        return result
    ImageGrab.grab().save(args.out/'before.png')
    USER.WindowFromPoint.argtypes=[W.POINT]
    USER.WindowFromPoint.restype=W.HWND
    def verify_target():
        hwnd=USER.WindowFromPoint(W.POINT(*args.point));pid=W.DWORD()
        USER.GetWindowThreadProcessId(hwnd,ctypes.byref(pid))
        if args.shell_point:
            if psutil.Process(pid.value).name().lower()!='explorer.exe':
                raise RuntimeError('Observed shell point is covered by another process; no click sent')
        elif pid.value!=args.pid:
            raise RuntimeError('Target point is covered by another process; no click sent')
    verify_target()
    USER.SetCursorPos(*args.point)
    point=W.POINT();USER.GetCursorPos(ctypes.byref(point))
    if (point.x,point.y)!=tuple(args.point):raise RuntimeError('Pointer moved before click')
    verify_target()
    down,up=(2,4) if args.button=='left' else (8,16)
    start=time.perf_counter();mouse(down);mouse(up)
    report=[];shots=[]
    for frame in range(args.frames):
        shot=ImageGrab.grab();elapsed=time.perf_counter()-start
        geometry=windows()
        shots.append(shot)
        report.append({'frame':frame,'seconds':elapsed,'windows':geometry})
    for frame,shot in enumerate(shots):shot.save(args.out/f'{frame:03}.png')
    (args.out/'frames.json').write_text(json.dumps(report,indent=2),encoding='utf-8')
    print(json.dumps({'frames':len(report),'seconds':report[-1]['seconds'],'out':str(args.out)}))


if __name__=='__main__':main()
